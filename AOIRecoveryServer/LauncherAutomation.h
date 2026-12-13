#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <cwchar>
#include <thread>
#include <chrono>

namespace AOILauncher
{
    inline void WaitMs(int milliseconds)
    {
        std::this_thread::sleep_for(
            std::chrono::milliseconds(milliseconds)
        );
    }

    inline HWND FindWindowByTitle(const wchar_t* expectedTitle)
    {
        struct SearchData
        {
            const wchar_t* title;
            HWND result;
        };

        SearchData data = { expectedTitle, nullptr };

        EnumWindows(
            [](HWND hwnd, LPARAM param) -> BOOL
            {
                SearchData* search =
                    reinterpret_cast<SearchData*>(param);

                if (!IsWindowVisible(hwnd))
                    return TRUE;

                wchar_t title[256] = {};

                GetWindowTextW(
                    hwnd,
                    title,
                    256
                );

                if (wcscmp(title, search->title) == 0)
                {
                    search->result = hwnd;
                    return FALSE;
                }

                return TRUE;
            },
            reinterpret_cast<LPARAM>(&data)
                );

        return data.result;
    }

    inline bool BringToFront(HWND hwnd)
    {
        if (!hwnd || !IsWindow(hwnd))
            return false;

        if (IsIconic(hwnd))
            ShowWindow(hwnd, SW_RESTORE);
        else
            ShowWindow(hwnd, SW_SHOW);

        DWORD targetThread =
            GetWindowThreadProcessId(hwnd, nullptr);

        DWORD currentThread =
            GetCurrentThreadId();

        bool attached = false;

        if (targetThread != currentThread)
        {
            attached = AttachThreadInput(
                currentThread,
                targetThread,
                TRUE
            ) != FALSE;
        }

        BringWindowToTop(hwnd);
        SetForegroundWindow(hwnd);
        SetActiveWindow(hwnd);

        WaitMs(400);

        if (attached)
        {
            AttachThreadInput(
                currentThread,
                targetThread,
                FALSE
            );
        }

        return GetForegroundWindow() == hwnd;
    }

    inline bool ClickRelative(
        HWND hwnd,
        double xRatio,
        double yRatio
    )
    {
        if (!hwnd || !IsWindow(hwnd))
            return false;

        RECT rect = {};

        if (!GetWindowRect(hwnd, &rect))
            return false;

        int width = rect.right - rect.left;
        int height = rect.bottom - rect.top;

        if (width <= 0 || height <= 0)
            return false;

        int x = rect.left +
            static_cast<int>(width * xRatio);

        int y = rect.top +
            static_cast<int>(height * yRatio);

        if (!SetCursorPos(x, y))
            return false;

        WaitMs(150);

        INPUT inputs[2] = {};

        inputs[0].type = INPUT_MOUSE;
        inputs[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;

        inputs[1].type = INPUT_MOUSE;
        inputs[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;

        return SendInput(
            2,
            inputs,
            sizeof(INPUT)
        ) == 2;
    }

    inline HWND FindConfirmationPopup(HWND launcher)
    {
        if (!launcher)
            return nullptr;

        RECT launcherRect = {};

        if (!GetWindowRect(launcher, &launcherRect))
            return nullptr;

        struct SearchData
        {
            RECT launcherRect;
            HWND result;
        };

        SearchData data = { launcherRect, nullptr };

        EnumWindows(
            [](HWND hwnd, LPARAM param) -> BOOL
            {
                SearchData* search =
                    reinterpret_cast<SearchData*>(param);

                if (!IsWindowVisible(hwnd))
                    return TRUE;

                wchar_t title[256] = {};

                GetWindowTextW(
                    hwnd,
                    title,
                    256
                );

                if (wcscmp(title, L"Close Program(s)") != 0)
                    return TRUE;

                RECT popupRect = {};

                if (!GetWindowRect(hwnd, &popupRect))
                    return TRUE;

                int centerX =
                    (popupRect.left + popupRect.right) / 2;

                int centerY =
                    (popupRect.top + popupRect.bottom) / 2;

                if (centerX >= search->launcherRect.left &&
                    centerX <= search->launcherRect.right &&
                    centerY >= search->launcherRect.top &&
                    centerY <= search->launcherRect.bottom)
                {
                    search->result = hwnd;
                    return FALSE;
                }

                return TRUE;
            },
            reinterpret_cast<LPARAM>(&data)
                );

        return data.result;
    }

    inline bool WaitForPopup(
        HWND launcher,
        HWND& popup,
        int timeoutSeconds
    )
    {
        for (int i = 0; i < timeoutSeconds * 10; ++i)
        {
            popup = FindConfirmationPopup(launcher);

            if (popup)
                return true;

            WaitMs(100);
        }

        return false;
    }

    inline bool WaitForPopupClosed(
        HWND popup,
        int timeoutSeconds
    )
    {
        for (int i = 0; i < timeoutSeconds * 10; ++i)
        {
            if (!IsWindow(popup) || !IsWindowVisible(popup))
                return true;

            WaitMs(100);
        }

        return false;
    }

    inline bool ClickCloseAll(HWND launcher)
    {
        if (!BringToFront(launcher))
            return false;

        return ClickRelative(
            launcher,
            0.460,
            0.955
        );
    }

    inline bool ClickYes(HWND popup)
    {
        if (!BringToFront(popup))
            return false;

        return ClickRelative(
            popup,
            0.578,
            0.850
        );
    }

    inline bool ClickLaunch(HWND launcher)
    {
        if (!BringToFront(launcher))
            return false;

        return ClickRelative(
            launcher,
            0.130,
            0.955
        );
    }
}
