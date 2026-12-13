#pragma once

#include <windows.h>
#include <string>
#include <algorithm>
#include <cwctype>

namespace F4XAutomation
{
    // Tìm cửa sổ F4X theo tiêu đề hoặc tên tiến trình.
    struct WindowSearchData
    {
        HWND result;
    };

    inline bool ContainsIgnoreCase(
        const std::wstring& source,
        const std::wstring& keyword)
    {
        std::wstring a = source;
        std::wstring b = keyword;

        std::transform(
            a.begin(), a.end(), a.begin(),
            [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); }
        );

        std::transform(
            b.begin(), b.end(), b.begin(),
            [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); }
        );

        return a.find(b) != std::wstring::npos;
    }

    inline bool IsF4XProcess(HWND hwnd)
    {
        DWORD processId = 0;
        GetWindowThreadProcessId(hwnd, &processId);

        if (processId == 0)
            return false;

        HANDLE process = OpenProcess(
            PROCESS_QUERY_LIMITED_INFORMATION,
            FALSE,
            processId
        );

        if (!process)
            return false;

        wchar_t path[MAX_PATH] = {};

        DWORD pathLength = MAX_PATH;

        bool success = QueryFullProcessImageNameW(
            process,
            0,
            path,
            &pathLength
        ) != FALSE;

        CloseHandle(process);

        if (!success)
            return false;

        std::wstring processPath(path, pathLength);

        const size_t separator = processPath.find_last_of(L"\\/");

        std::wstring fileName =
            separator == std::wstring::npos
            ? processPath
            : processPath.substr(separator + 1);

        return ContainsIgnoreCase(fileName, L"F4X");
    }

    inline BOOL CALLBACK EnumWindowsProc(
        HWND hwnd,
        LPARAM lParam)
    {
        WindowSearchData* data =
            reinterpret_cast<WindowSearchData*>(lParam);

        if (!IsWindowVisible(hwnd))
            return TRUE;

        wchar_t title[512] = {};

        GetWindowTextW(hwnd, title, 512);

        const std::wstring windowTitle(title);

        const bool titleMatches =
            ContainsIgnoreCase(windowTitle, L"F4X");

        const bool processMatches =
            IsF4XProcess(hwnd);

        if (titleMatches || processMatches)
        {
            data->result = hwnd;
            return FALSE;
        }

        return TRUE;
    }

    inline HWND FindF4XWindow()
    {
        WindowSearchData data = {};
        data.result = nullptr;

        EnumWindows(
            EnumWindowsProc,
            reinterpret_cast<LPARAM>(&data)
        );

        return data.result;
    }

    // Đưa cửa sổ F4X lên phía trước.
    inline bool ActivateWindow(HWND hwnd)
    {
        if (!hwnd || !IsWindow(hwnd))
            return false;

        ShowWindow(hwnd, SW_RESTORE);

        const DWORD currentThreadId =
            GetCurrentThreadId();

        const DWORD targetThreadId =
            GetWindowThreadProcessId(hwnd, nullptr);

        const HWND foregroundWindow =
            GetForegroundWindow();

        const DWORD foregroundThreadId =
            foregroundWindow
            ? GetWindowThreadProcessId(foregroundWindow, nullptr)
            : 0;

        if (foregroundThreadId != 0 &&
            foregroundThreadId != currentThreadId)
        {
            AttachThreadInput(
                currentThreadId,
                foregroundThreadId,
                TRUE
            );
        }

        if (targetThreadId != 0 &&
            targetThreadId != currentThreadId)
        {
            AttachThreadInput(
                currentThreadId,
                targetThreadId,
                TRUE
            );
        }

        SetForegroundWindow(hwnd);
        BringWindowToTop(hwnd);
        SetFocus(hwnd);

        Sleep(300);

        const bool activated =
            GetForegroundWindow() == hwnd;

        if (targetThreadId != 0 &&
            targetThreadId != currentThreadId)
        {
            AttachThreadInput(
                currentThreadId,
                targetThreadId,
                FALSE
            );
        }

        if (foregroundThreadId != 0 &&
            foregroundThreadId != currentThreadId)
        {
            AttachThreadInput(
                currentThreadId,
                foregroundThreadId,
                FALSE
            );
        }

        return activated;
    }

    // Click nút START dựa trên kích thước cửa sổ F4X.
    inline bool ClickStart()
    {
        HWND hwnd = FindF4XWindow();

        if (!hwnd)
        {
            return false;
        }

        if (!ActivateWindow(hwnd))
        {
            return false;
        }

        RECT clientRect = {};

        if (!GetClientRect(hwnd, &clientRect))
        {
            return false;
        }

        const int width =
            clientRect.right - clientRect.left;

        const int height =
            clientRect.bottom - clientRect.top;

        if (width <= 0 || height <= 0)
        {
            return false;
        }

        // Tọa độ tâm nút Start theo ảnh 1600x900.
        const int clientX =
            static_cast<int>(width * 0.045);

        const int clientY =
            static_cast<int>(height * 0.4355);

        POINT screenPoint = {};
        screenPoint.x = clientX;
        screenPoint.y = clientY;

        if (!ClientToScreen(hwnd, &screenPoint))
        {
            return false;
        }

        if (!SetCursorPos(screenPoint.x, screenPoint.y))
        {
            return false;
        }

        Sleep(200);

        INPUT inputs[2] = {};

        inputs[0].type = INPUT_MOUSE;
        inputs[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;

        inputs[1].type = INPUT_MOUSE;
        inputs[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;

        const UINT sent = SendInput(
            2,
            inputs,
            sizeof(INPUT)
        );

        if (sent != 2)
        {
            return false;
        }

        return true;
    }
}
