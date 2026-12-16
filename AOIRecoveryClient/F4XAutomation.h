#pragma once

#include <windows.h>
#include <UIAutomation.h>
#include <string>
#include <algorithm>
#include <cwctype>

#pragma comment(lib, "Uiautomationcore.lib")
#pragma comment(lib, "Ole32.lib")
#pragma comment(lib, "OleAut32.lib")

namespace F4XAutomation
{
    // ========================================================
    // STRING HELPERS
    // ========================================================

    inline std::wstring ToLower(std::wstring value)
    {
        std::transform(
            value.begin(),
            value.end(),
            value.begin(),
            [](wchar_t c)
            {
                return static_cast<wchar_t>(towlower(c));
            }
        );

        return value;
    }

    inline bool ContainsF4X(const std::wstring& value)
    {
        return ToLower(value).find(L"f4x") != std::wstring::npos;
    }

    // ========================================================
    // GET PROCESS PATH
    // ========================================================

    inline bool GetProcessImagePath(
        DWORD processId,
        std::wstring& path)
    {
        path.clear();

        HANDLE process = OpenProcess(
            PROCESS_QUERY_LIMITED_INFORMATION,
            FALSE,
            processId
        );

        if (!process)
            return false;

        wchar_t buffer[MAX_PATH] = {};
        DWORD size = MAX_PATH;

        BOOL result = QueryFullProcessImageNameW(
            process,
            0,
            buffer,
            &size
        );

        CloseHandle(process);

        if (!result)
            return false;

        path.assign(buffer, size);

        return true;
    }

    // ========================================================
    // FIND F4X WINDOW
    // ========================================================

    struct WindowSearch
    {
        HWND hwnd = nullptr;
    };

    inline BOOL CALLBACK FindF4XWindowProc(
        HWND hwnd,
        LPARAM lParam)
    {
        WindowSearch* search =
            reinterpret_cast<WindowSearch*>(lParam);

        if (!IsWindowVisible(hwnd))
            return TRUE;

        wchar_t title[512] = {};

        GetWindowTextW(
            hwnd,
            title,
            512
        );

        DWORD processId = 0;

        GetWindowThreadProcessId(
            hwnd,
            &processId
        );

        std::wstring processPath;

        bool processMatches =
            GetProcessImagePath(processId, processPath) &&
            ContainsF4X(processPath);

        if (ContainsF4X(title) || processMatches)
        {
            search->hwnd = hwnd;
            return FALSE;
        }

        return TRUE;
    }

    inline HWND FindF4XWindow()
    {
        WindowSearch search;

        EnumWindows(
            FindF4XWindowProc,
            reinterpret_cast<LPARAM>(&search)
        );

        return search.hwnd;
    }

    // ========================================================
    // CLICK START USING WINDOWS UI AUTOMATION
    // ========================================================

    inline bool ClickStart()
    {
        HRESULT comResult = CoInitializeEx(
            nullptr,
            COINIT_APARTMENTTHREADED
        );

        bool mustUninitialize = SUCCEEDED(comResult);

        if (FAILED(comResult) &&
            comResult != RPC_E_CHANGED_MODE)
        {
            return false;
        }

        // ----------------------------------------------------
        // Initialize UI Automation
        // ----------------------------------------------------

        IUIAutomation* automation = nullptr;

        HRESULT hr = CoCreateInstance(
            CLSID_CUIAutomation,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&automation)
        );

        if (FAILED(hr) || !automation)
        {
            if (mustUninitialize)
                CoUninitialize();

            return false;
        }

        bool clicked = false;

        // ----------------------------------------------------
        // Find F4X window
        // ----------------------------------------------------

        HWND hwnd = FindF4XWindow();

        if (!hwnd)
        {
            automation->Release();

            if (mustUninitialize)
                CoUninitialize();

            return false;
        }

        // ----------------------------------------------------
        // Activate F4X
        // ----------------------------------------------------

        ShowWindow(hwnd, SW_RESTORE);

        SetForegroundWindow(hwnd);

        Sleep(200);

        // ----------------------------------------------------
        // Get UI Automation root element
        // ----------------------------------------------------

        IUIAutomationElement* root = nullptr;

        hr = automation->ElementFromHandle(
            hwnd,
            &root
        );

        if (SUCCEEDED(hr) && root)
        {
            // ------------------------------------------------
            // Condition 1: ControlType = Button
            // ------------------------------------------------

            VARIANT typeValue;

            VariantInit(&typeValue);

            typeValue.vt = VT_I4;
            typeValue.lVal = UIA_ButtonControlTypeId;

            IUIAutomationCondition* typeCondition = nullptr;

            HRESULT typeHr =
                automation->CreatePropertyCondition(
                    UIA_ControlTypePropertyId,
                    typeValue,
                    &typeCondition
                );

            // ------------------------------------------------
            // Condition 2: Name = Start
            // ------------------------------------------------

            VARIANT nameValue;

            VariantInit(&nameValue);

            nameValue.vt = VT_BSTR;
            nameValue.bstrVal = SysAllocString(L"Start");

            IUIAutomationCondition* nameCondition = nullptr;

            HRESULT nameHr =
                automation->CreatePropertyCondition(
                    UIA_NamePropertyId,
                    nameValue,
                    &nameCondition
                );

            // ------------------------------------------------
            // Combine both conditions
            // ------------------------------------------------

            IUIAutomationCondition* exactCondition = nullptr;

            if (SUCCEEDED(typeHr) && SUCCEEDED(nameHr))
            {
                automation->CreateAndCondition(
                    typeCondition,
                    nameCondition,
                    &exactCondition
                );
            }

            // ------------------------------------------------
            // Search Start button
            // ------------------------------------------------

            IUIAutomationElementArray* matches = nullptr;

            if (exactCondition)
            {
                hr = root->FindAll(
                    TreeScope_Subtree,
                    exactCondition,
                    &matches
                );
            }

            if (SUCCEEDED(hr) && matches)
            {
                int count = 0;

                matches->get_Length(&count);

                // Chỉ xử lý khi tìm thấy duy nhất một nút Start.
                if (count == 1)
                {
                    IUIAutomationElement* button = nullptr;

                    if (SUCCEEDED(matches->GetElement(
                        0,
                        &button
                    )) && button)
                    {
                        BOOL enabled = FALSE;

                        button->get_CurrentIsEnabled(
                            &enabled
                        );

                        if (enabled)
                        {
                            // --------------------------------
                            // Invoke Start button
                            // --------------------------------

                            IUIAutomationInvokePattern* invoke = nullptr;

                            HRESULT invokeHr =
                                button->GetCurrentPatternAs(
                                    UIA_InvokePatternId,
                                    IID_PPV_ARGS(&invoke)
                                );

                            if (SUCCEEDED(invokeHr) && invoke)
                            {
                                clicked = SUCCEEDED(
                                    invoke->Invoke()
                                );

                                invoke->Release();
                            }
                        }

                        button->Release();
                    }
                }
            }

            // ------------------------------------------------
            // Release resources
            // ------------------------------------------------

            if (matches)
                matches->Release();

            if (exactCondition)
                exactCondition->Release();

            if (nameCondition)
                nameCondition->Release();

            if (typeCondition)
                typeCondition->Release();

            VariantClear(&nameValue);
            VariantClear(&typeValue);

            root->Release();
        }

        automation->Release();

        if (mustUninitialize)
            CoUninitialize();

        return clicked;
    }
}
