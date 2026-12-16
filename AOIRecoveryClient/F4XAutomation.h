#pragma once

#include <windows.h>
#include <iostream>
#include <vector>

namespace F4XAutomation
{
    // ========================================================
    // CONFIGURATION
    // ========================================================

    constexpr int SCREEN_WIDTH = 1600;
    constexpr int SCREEN_HEIGHT = 900;

    // Vùng nút Start theo ảnh mẫu
    constexpr int START_LEFT = 5;
    constexpr int START_TOP = 347;
    constexpr int START_RIGHT = 140;
    constexpr int START_BOTTOM = 437;

    // Vùng biểu tượng Play màu xanh
    constexpr int ICON_LEFT = 45;
    constexpr int ICON_TOP = 355;
    constexpr int ICON_RIGHT = 100;
    constexpr int ICON_BOTTOM = 400;

    // Tọa độ click nằm bên trong nút Start
    constexpr int START_CLICK_X = 72;
    constexpr int START_CLICK_Y = 392;

    // Số pixel xanh tối thiểu để xác nhận biểu tượng
    constexpr int MIN_BLUE_PIXELS = 35;

    // ========================================================
    // CAPTURE SCREEN
    // ========================================================

    inline bool CaptureScreen(
        HDC& memoryDC,
        HBITMAP& bitmap,
        HGDIOBJ& oldBitmap)
    {
        HDC screenDC = GetDC(nullptr);

        if (!screenDC)
            return false;

        memoryDC = CreateCompatibleDC(screenDC);

        bitmap = CreateCompatibleBitmap(
            screenDC,
            SCREEN_WIDTH,
            SCREEN_HEIGHT
        );

        if (!memoryDC || !bitmap)
        {
            if (memoryDC)
                DeleteDC(memoryDC);

            if (bitmap)
                DeleteObject(bitmap);

            ReleaseDC(nullptr, screenDC);
            return false;
        }

        oldBitmap = SelectObject(memoryDC, bitmap);

        BOOL result = BitBlt(
            memoryDC,
            0,
            0,
            SCREEN_WIDTH,
            SCREEN_HEIGHT,
            screenDC,
            0,
            0,
            SRCCOPY | CAPTUREBLT
        );

        ReleaseDC(nullptr, screenDC);

        return result != FALSE;
    }

    // ========================================================
    // DETECT BLUE PLAY ICON
    // ========================================================

    inline bool IsBluePixel(COLORREF color)
    {
        int r = GetRValue(color);
        int g = GetGValue(color);
        int b = GetBValue(color);

        // Đặc trưng màu xanh của biểu tượng Play
        return
            b > 130 &&
            b > r * 1.25 &&
            b > g * 1.05 &&
            g > 35;
    }

    inline bool DetectStartIcon(HDC memoryDC)
    {
        int bluePixels = 0;

        for (int y = ICON_TOP; y < ICON_BOTTOM; y++)
        {
            for (int x = ICON_LEFT; x < ICON_RIGHT; x++)
            {
                COLORREF color = GetPixel(
                    memoryDC,
                    x,
                    y
                );

                if (color == CLR_INVALID)
                    continue;

                if (IsBluePixel(color))
                    bluePixels++;
            }
        }

        std::cout
            << "[DEBUG] Start icon blue pixels: "
            << bluePixels
            << std::endl;

        return bluePixels >= MIN_BLUE_PIXELS;
    }

    // ========================================================
    // CLICK START
    // ========================================================

    inline bool ClickStart()
    {
        std::cout
            << "[INFO] Starting F4X Start image detection..."
            << std::endl;

        // ----------------------------------------------------
        // Verify desktop resolution
        // ----------------------------------------------------

        int screenWidth = GetSystemMetrics(SM_CXSCREEN);
        int screenHeight = GetSystemMetrics(SM_CYSCREEN);

        if (screenWidth != SCREEN_WIDTH ||
            screenHeight != SCREEN_HEIGHT)
        {
            std::cout
                << "[ERROR] Screen resolution mismatch."
                << std::endl;

            return false;
        }

        // ----------------------------------------------------
        // Capture screen
        // ----------------------------------------------------

        HDC memoryDC = nullptr;
        HBITMAP bitmap = nullptr;
        HGDIOBJ oldBitmap = nullptr;

        if (!CaptureScreen(
            memoryDC,
            bitmap,
            oldBitmap
        ))
        {
            std::cout
                << "[ERROR] Screen capture failed."
                << std::endl;

            return false;
        }

        // ----------------------------------------------------
        // Detect Start icon
        // ----------------------------------------------------

        bool detected = DetectStartIcon(memoryDC);

        SelectObject(memoryDC, oldBitmap);

        DeleteObject(bitmap);
        DeleteDC(memoryDC);

        if (!detected)
        {
            std::cout
                << "[ERROR] Start button not recognized."
                << std::endl;

            return false;
        }

        std::cout
            << "[SUCCESS] Start icon detected."
            << std::endl;

        // ----------------------------------------------------
        // Click only after successful detection
        // ----------------------------------------------------

        SetCursorPos(
            START_CLICK_X,
            START_CLICK_Y
        );

        Sleep(200);

        INPUT inputs[2] = {};

        inputs[0].type = INPUT_MOUSE;
        inputs[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;

        inputs[1].type = INPUT_MOUSE;
        inputs[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;

        UINT result = SendInput(
            2,
            inputs,
            sizeof(INPUT)
        );

        if (result != 2)
        {
            std::cout
                << "[ERROR] Start click failed."
                << std::endl;

            return false;
        }

        std::cout
            << "[SUCCESS] F4X Start clicked."
            << std::endl;

        return true;
    }
}
