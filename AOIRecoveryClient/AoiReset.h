#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Security.Cryptography.h>

#include <iostream>
#include <vector>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <regex>
#include <string>
#include <sstream>
#include <iomanip>
#include <functional>

namespace AOIReset
{
    using namespace winrt;
    using namespace Windows::Media::Ocr;
    using namespace Windows::Graphics::Imaging;
    using namespace Windows::Security::Cryptography;

    struct ImageData
    {
        int width = 0;
        int height = 0;
        std::vector<unsigned char> pixels;
    };

    struct PopupRect
    {
        int left = 0;
        int top = 0;
        int right = 0;
        int bottom = 0;
        int pixelCount = 0;

        int Width() const { return right - left + 1; }
        int Height() const { return bottom - top + 1; }

        bool Found() const
        {
            return Width() > 0 && Height() > 0;
        }
    };

    // Các mã lỗi được phép RESET.
    inline const std::vector<std::string>& AllowedErrorCodes()
    {
        static const std::vector<std::string> codes =
        {
            "A4.0002",
            "A4.0003",
            "A4.0108",
            "A4.0109",
            "A4.0450",
            "A4.0451"
        };

        return codes;
    }

    // Khởi tạo WinRT cho Windows OCR.
    inline bool InitializeOcr()
    {
        static thread_local bool initialized = false;

        if (initialized)
            return true;

        try
        {
            winrt::init_apartment(
                winrt::apartment_type::multi_threaded);

            initialized = true;
            return true;
        }
        catch (winrt::hresult_error const& e)
        {
            if (e.code() == RPC_E_CHANGED_MODE)
            {
                initialized = true;
                return true;
            }

            std::cout << "[OCR ERROR] "
                << winrt::to_string(e.message())
                << std::endl;

            return false;
        }
    }

    inline bool CaptureScreen(ImageData& output)
    {
        int width = GetSystemMetrics(SM_CXSCREEN);
        int height = GetSystemMetrics(SM_CYSCREEN);

        if (width <= 0 || height <= 0)
            return false;

        HDC screenDC = GetDC(nullptr);
        if (!screenDC)
            return false;

        HDC memoryDC = CreateCompatibleDC(screenDC);

        if (!memoryDC)
        {
            ReleaseDC(nullptr, screenDC);
            return false;
        }

        BITMAPINFO bitmapInfo{};
        bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bitmapInfo.bmiHeader.biWidth = width;
        bitmapInfo.bmiHeader.biHeight = -height;
        bitmapInfo.bmiHeader.biPlanes = 1;
        bitmapInfo.bmiHeader.biBitCount = 32;
        bitmapInfo.bmiHeader.biCompression = BI_RGB;

        void* bitmapData = nullptr;

        HBITMAP bitmap = CreateDIBSection(
            screenDC,
            &bitmapInfo,
            DIB_RGB_COLORS,
            &bitmapData,
            nullptr,
            0);

        if (!bitmap || !bitmapData)
        {
            if (bitmap)
                DeleteObject(bitmap);

            DeleteDC(memoryDC);
            ReleaseDC(nullptr, screenDC);
            return false;
        }

        HGDIOBJ oldBitmap = SelectObject(memoryDC, bitmap);

        bool copied = BitBlt(
            memoryDC,
            0,
            0,
            width,
            height,
            screenDC,
            0,
            0,
            SRCCOPY | CAPTUREBLT) != FALSE;

        if (copied)
        {
            output.width = width;
            output.height = height;

            size_t dataSize =
                static_cast<size_t>(width) *
                static_cast<size_t>(height) * 4;

            output.pixels.resize(dataSize);

            memcpy(
                output.pixels.data(),
                bitmapData,
                dataSize);
        }

        SelectObject(memoryDC, oldBitmap);
        DeleteObject(bitmap);
        DeleteDC(memoryDC);
        ReleaseDC(nullptr, screenDC);

        return copied;
    }

    inline bool IsPopupRedPixel(
        const ImageData& image,
        int x,
        int y)
    {
        const unsigned char* pixel =
            &image.pixels[
                (static_cast<size_t>(y) *
                    image.width + x) * 4];

        int blue = pixel[0];
        int green = pixel[1];
        int red = pixel[2];

        return red >= 170 &&
            green <= 90 &&
            blue <= 90 &&
            red >= green * 2 &&
            red >= blue * 2;
    }

    // Tìm tất cả popup viền đỏ, không chỉ popup lớn nhất.
    inline std::vector<PopupRect> FindTimeoutPopups(
        const ImageData& image)
    {
        std::vector<PopupRect> results;

        if (image.width <= 0 ||
            image.height <= 0 ||
            image.pixels.empty())
        {
            return results;
        }

        const size_t totalPixels =
            static_cast<size_t>(image.width) *
            image.height;

        std::vector<unsigned char> visited(totalPixels, 0);
        std::vector<int> queue;

        queue.reserve(10000);

        for (int y = 0; y < image.height; ++y)
        {
            for (int x = 0; x < image.width; ++x)
            {
                size_t startIndex =
                    static_cast<size_t>(y) *
                    image.width + x;

                if (visited[startIndex] ||
                    !IsPopupRedPixel(image, x, y))
                {
                    continue;
                }

                queue.clear();
                queue.push_back(static_cast<int>(startIndex));
                visited[startIndex] = 1;

                PopupRect candidate;

                candidate.left = candidate.right = x;
                candidate.top = candidate.bottom = y;

                size_t head = 0;

                while (head < queue.size())
                {
                    int index = queue[head++];

                    int currentX = index % image.width;
                    int currentY = index / image.width;

                    ++candidate.pixelCount;

                    candidate.left =
                        (std::min)(candidate.left, currentX);

                    candidate.right =
                        (std::max)(candidate.right, currentX);

                    candidate.top =
                        (std::min)(candidate.top, currentY);

                    candidate.bottom =
                        (std::max)(candidate.bottom, currentY);

                    for (int dy = -1; dy <= 1; ++dy)
                    {
                        for (int dx = -1; dx <= 1; ++dx)
                        {
                            if (dx == 0 && dy == 0)
                                continue;

                            int nx = currentX + dx;
                            int ny = currentY + dy;

                            if (nx < 0 ||
                                nx >= image.width ||
                                ny < 0 ||
                                ny >= image.height)
                            {
                                continue;
                            }

                            size_t nextIndex =
                                static_cast<size_t>(ny) *
                                image.width + nx;

                            if (visited[nextIndex] ||
                                !IsPopupRedPixel(image, nx, ny))
                            {
                                continue;
                            }

                            visited[nextIndex] = 1;
                            queue.push_back(
                                static_cast<int>(nextIndex));
                        }
                    }
                }

                int w = candidate.Width();
                int h = candidate.Height();

                if (w <= 0 || h <= 0)
                    continue;

                double aspectRatio =
                    static_cast<double>(w) / h;

                bool validSize =
                    w >= 600 && w <= 850 &&
                    h >= 130 && h <= 300;

                bool validRatio =
                    aspectRatio >= 2.5 &&
                    aspectRatio <= 5.5;

                bool validPixelCount =
                    candidate.pixelCount >= 1500;

                if (validSize &&
                    validRatio &&
                    validPixelCount)
                {
                    results.push_back(candidate);
                }
            }
        }

        std::sort(
            results.begin(),
            results.end(),
            [](const PopupRect& a, const PopupRect& b)
            {
                return a.pixelCount > b.pixelCount;
            });

        return results;
    }

    // Chỉ OCR vùng phía trên popup, nơi chứa mã lỗi.
    // Phóng to ảnh 3 lần để cải thiện khả năng nhận diện.
    inline bool RecognizePopupText(
        const ImageData& image,
        const PopupRect& popup,
        std::string& recognizedText)
    {
        try
        {
            // Vùng OCR: 90% chiều rộng, 48% chiều cao phía trên.
            int popupWidth = popup.Width();
            int popupHeight = popup.Height();

            int left = popup.left +
                static_cast<int>(popupWidth * 0.05);

            int right = popup.left +
                static_cast<int>(popupWidth * 0.95);

            int top = popup.top +
                static_cast<int>(popupHeight * 0.05);

            int bottom = popup.top +
                static_cast<int>(popupHeight * 0.48);

            left = (std::max)(0, left);
            top = (std::max)(0, top);
            right = (std::min)(image.width - 1, right);
            bottom = (std::min)(image.height - 1, bottom);

            int width = right - left + 1;
            int height = bottom - top + 1;

            if (width <= 0 || height <= 0)
                return false;

            // Phóng to ảnh 3 lần.
            const int scale = 3;

            int scaledWidth = width * scale;
            int scaledHeight = height * scale;

            std::vector<uint8_t> scaledPixels(
                static_cast<size_t>(scaledWidth) *
                scaledHeight * 4);

            // Phóng to bằng phương pháp nearest-neighbor.
            for (int y = 0; y < scaledHeight; ++y)
            {
                int sourceY = y / scale;

                for (int x = 0; x < scaledWidth; ++x)
                {
                    int sourceX = x / scale;

                    const unsigned char* source =
                        &image.pixels[
                            (static_cast<size_t>(top + sourceY) *
                                image.width + left + sourceX) * 4];

                    unsigned char* destination =
                        &scaledPixels[
                            (static_cast<size_t>(y) *
                                scaledWidth + x) * 4];

                    memcpy(destination, source, 4);
                }
            }

            auto buffer =
                CryptographicBuffer::CreateFromByteArray(
                    winrt::array_view<uint8_t const>(
                        scaledPixels.data(),
                        scaledPixels.size()));

            auto bitmap =
                SoftwareBitmap::CreateCopyFromBuffer(
                    buffer,
                    BitmapPixelFormat::Bgra8,
                    scaledWidth,
                    scaledHeight,
                    BitmapAlphaMode::Ignore);

            auto engine =
                OcrEngine::TryCreateFromUserProfileLanguages();

            if (!engine)
            {
                std::cout
                    << "[OCR ERROR] Windows OCR engine unavailable."
                    << std::endl;

                return false;
            }

            auto result = engine.RecognizeAsync(bitmap).get();

            std::ostringstream textStream;

            auto lines = result.Lines();

            for (int i = 0; i < static_cast<int>(lines.Size()); ++i)
            {
                auto line = lines.GetAt(i);

                textStream
                    << winrt::to_string(line.Text())
                    << " ";
            }

            recognizedText = textStream.str();

            return !recognizedText.empty();
        }
        catch (winrt::hresult_error const& e)
        {
            std::cout
                << "[OCR ERROR] "
                << winrt::to_string(e.message())
                << std::endl;

            return false;
        }
        catch (...)
        {
            std::cout
                << "[OCR ERROR] Unknown OCR exception."
                << std::endl;

            return false;
        }
    }

    // Xóa khoảng trắng, chuyển chữ thường thành chữ hoa.
    inline std::string NormalizeOcrText(
        const std::string& input)
    {
        std::string output;

        for (unsigned char c : input)
        {
            if (std::isspace(c))
                continue;

            output.push_back(
                static_cast<char>(std::toupper(c)));
        }

        return output;
    }

    inline std::string FindAllowedErrorCode(
        const std::string& ocrText)
    {
        std::string normalized =
            NormalizeOcrText(ocrText);

        // Các trường hợp OCR đọc sai đã quan sát được.
        // Chỉ ánh xạ những mẫu cụ thể, không thay U thành 04
        // trên toàn bộ nội dung OCR.
        static const std::vector<std::pair<std::string, std::string>>
            ocrCorrections =
        {
            { "A4.U51", "A4.0451" }
        };

        for (const auto& correction : ocrCorrections)
        {
            if (normalized.find(correction.first) !=
                std::string::npos)
            {
                return correction.second;
            }
        }

        // Kiểm tra 6 mã lỗi hợp lệ.
        for (const auto& code : AllowedErrorCodes())
        {
            if (normalized.find(code) != std::string::npos)
            {
                return code;
            }
        }

        return "";
    }

    inline bool ClickAt(int x, int y)
    {
        if (!SetCursorPos(x, y))
            return false;

        Sleep(300);

        INPUT inputs[2]{};

        inputs[0].type = INPUT_MOUSE;
        inputs[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;

        inputs[1].type = INPUT_MOUSE;
        inputs[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;

        return SendInput(
            2,
            inputs,
            sizeof(INPUT)) == 2;
    }

    inline bool ClickReset(
        bool requireAllowedCode = true,
        const std::function<bool(const std::string&)>& allowReset = {})
    {
        /*std::cout
            << "\n[INFO] Starting AOI RESET detection..."
            << std::endl;*/

        if (!InitializeOcr())
        {
            std::cout
                << "[ERROR] OCR initialization failed. No click."
                << std::endl;

            return false;
        }

        ImageData screen;

        /*std::cout
            << "[INFO] Capturing screen..."
            << std::endl;*/

        if (!CaptureScreen(screen))
        {
            std::cout
                << "[ERROR] Screen capture failed."
                << std::endl;

            return false;
        }

        /*std::cout
            << "[DEBUG] Screen: "
            << screen.width << "x" << screen.height
            << std::endl;*/

        if (screen.width != 1600 ||
            screen.height != 900)
        {
            std::cout
                << "[WARNING] Resolution differs from reference."
                << std::endl;
        }

        /*std::cout
            << "[INFO] Searching red popups..."
            << std::endl;*/

        std::vector<PopupRect> popups =
            FindTimeoutPopups(screen);

        if (popups.empty())
        {
            /*std::cout
                << "[INFO] No red popup found."
                << std::endl;*/

            return false;
        }

        std::cout
            << "[INFO] Found "
            << popups.size()
            << " red popup candidate(s)."
            << std::endl;

        // Kiểm tra từng popup.
        for (size_t i = 0; i < popups.size(); ++i)
        {
            const PopupRect& popup = popups[i];

            std::cout
                << "\n[INFO] Checking popup "
                << (i + 1)
                << "/" << popups.size()
                << std::endl;

            std::cout
                << "[DEBUG] Bounds: "
                << popup.left << "," << popup.top
                << " -> "
                << popup.right << "," << popup.bottom
                << std::endl;

            if (!requireAllowedCode)
            {
                const int clickX =
                    popup.left + static_cast<int>(popup.Width() * 0.735);

                const int clickY =
                    popup.top + static_cast<int>(popup.Height() * 0.813);

                std::cout
                    << "[Info] Additional popup detected. Clicking RESET without OCR."
                    << std::endl;

                ClickAt(clickX, clickY);
                return true;
            }

            std::string ocrText;

            if (!RecognizePopupText(
                screen,
                popup,
                ocrText))
            {
                std::cout
                    << "[WARNING] OCR failed. Skipping popup."
                    << std::endl;

                continue;
            }

            std::cout
                << "[OCR] "
                << ocrText
                << std::endl;

            std::string matchedCode =
                FindAllowedErrorCode(ocrText);

            if (matchedCode.empty())
            {
                std::cout
                    << "[INFO] No allowed error code. Skipping."
                    << std::endl;

                continue;
            }

            std::cout
                << "[SUCCESS] Allowed error code detected: "
                << matchedCode
                << std::endl;

            // Cho Client kiểm tra giới hạn số lần RESET theo mã lỗi.
            // Nếu đã đạt giới hạn, giữ popup lại và không click.
            if (allowReset && !allowReset(matchedCode))
            {
                return false;
            }

            // Giữ nguyên tọa độ RESET tương đối
            // đã sử dụng trong phiên bản trước.
            int clickX =
                popup.left +
                static_cast<int>(popup.Width() * 0.735);

            int clickY =
                popup.top +
                static_cast<int>(popup.Height() * 0.813);

            if (clickX <= popup.left ||
                clickX >= popup.right ||
                clickY <= popup.top ||
                clickY >= popup.bottom)
            {
                std::cout
                    << "[ERROR] Invalid RESET position."
                    << std::endl;

                return false;
            }

            std::cout
                << "[INFO] Clicking RESET for "
                << matchedCode
                << " at "
                << clickX << "," << clickY
                << std::endl;

            if (!ClickAt(clickX, clickY))
            {
                std::cout
                    << "[ERROR] RESET click failed."
                    << std::endl;

                return false;
            }

            std::cout
                << "[SUCCESS] RESET click sent."
                << std::endl;

            return true;
        }

        std::cout
            << "\n[INFO] No popup contains an allowed error code."
            << std::endl;

        std::cout
            << "[INFO] RESET was NOT clicked."
            << std::endl;

        return false;
    }
}
