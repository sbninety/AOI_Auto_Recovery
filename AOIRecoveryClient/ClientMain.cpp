#define WIN32_LEAN_AND_MEAN
#define _RICHEDIT_VER 0x0500

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <richedit.h>

#include <string>
#include <thread>
#include <atomic>
#include <mutex>
#include <vector>
#include <sstream>
#include <iomanip>

#include "../Common/Config.h"
#include "../Common/Network.h"
#include "../Common/Logger.h"
#include "AoiReset.h"
#include "F4XAutomation.h"
#include <commctrl.h>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "Ws2_32.lib")

// ============================================================
// UI CONFIGURATION
// ============================================================

constexpr int CLIENT_WIDTH = 480;
constexpr int CLIENT_HEIGHT = 336;

constexpr int IDC_IP_EDIT = 1001;
constexpr int IDC_LOG_EDIT = 1002;

constexpr UINT WM_APP_LOG = WM_APP + 1;
constexpr UINT WM_APP_WORKER_STOPPED = WM_APP + 2;

constexpr UINT_PTR SWITCH_TIMER_ID = 1;
constexpr UINT SWITCH_TIMER_INTERVAL = 16;

// ============================================================
// COLORS - SAME AS SERVER
// ============================================================

const COLORREF UI_COLOR_BACKGROUND = RGB(255, 255, 255);

const COLORREF COLOR_TEXT = RGB(20, 30, 45);
const COLORREF COLOR_MUTED = RGB(120, 130, 145);

const COLORREF COLOR_GREEN = RGB(22, 163, 74);
const COLORREF COLOR_GREEN_LIGHT = RGB(220, 252, 231);

const COLORREF COLOR_RED = RGB(220, 38, 38);
const COLORREF COLOR_BLUE = RGB(96, 165, 250);
const COLORREF COLOR_YELLOW = RGB(250, 204, 21);

const COLORREF COLOR_LOG_BACKGROUND = RGB(17, 24, 39);
const COLORREF COLOR_LOG_TIME = RGB(147, 197, 253);

const COLORREF COLOR_SEPARATOR = RGB(229, 231, 235);

// ============================================================
// GLOBAL UI STATE
// ============================================================

HWND g_mainWindow = nullptr;
HWND g_ipEdit = nullptr;
HWND g_logEdit = nullptr;

HFONT g_fontNormal = nullptr;
HFONT g_fontTitle = nullptr;
HFONT g_fontSmall = nullptr;

HBRUSH g_backgroundBrush = nullptr;
HBRUSH g_editBrush = nullptr;

HMODULE g_richEditModule = nullptr;

float g_switchProgress = 0.0f;
float g_switchTarget = 0.0f;

HWND g_customScrollBar = nullptr;

bool g_scrollDragging = false;
int g_scrollDragOffset = 0;

constexpr COLORREF SCROLL_TRACK_COLOR = RGB(17, 24, 39);
constexpr COLORREF SCROLL_THUMB_COLOR = RGB(71, 85, 105);
constexpr COLORREF SCROLL_THUMB_HOVER = RGB(100, 116, 139);
constexpr COLORREF SCROLL_THUMB_DRAG = RGB(148, 163, 184);

constexpr int SCROLLBAR_WIDTH = 17;
constexpr int SCROLLBAR_THUMB_WIDTH = 6;
constexpr int SCROLLBAR_MIN_THUMB = 18;

const wchar_t* CUSTOM_SCROLLBAR_CLASS =
L"AOICustomLogScrollBar";

void UpdateCustomScrollBar();

// ============================================================
// GLOBAL WORKER STATE
// ============================================================

std::atomic<bool> g_clientRunning(false);
std::atomic<bool> g_workerActive(false);

std::atomic<SOCKET> g_activeSocket(INVALID_SOCKET);

std::thread g_workerThread;

static std::atomic<bool> g_responseReceived(false);
static std::atomic<bool> g_receiverFinished(false);

static std::mutex g_responseMutex;
static std::string g_serverResponse;

// ============================================================
// AOI ERROR RESET LIMIT
// ============================================================

// Chỉ RESET tối đa 5 popup liên tiếp có cùng mã lỗi.
// Khi mã lỗi thay đổi, bộ đếm bắt đầu lại từ 0.
static std::string g_lastResetErrorCode;
static int g_sameErrorResetCount = 0;
static bool g_resetLimitLogWritten = false;
static bool g_resetLimitBlockedThisCheck = false;

bool ShouldAllowResetForError(const std::string& errorCode)
{
    if (errorCode.empty())
        return false;

    if (errorCode != g_lastResetErrorCode)
    {
        g_lastResetErrorCode = errorCode;
        g_sameErrorResetCount = 0;
        g_resetLimitLogWritten = false;
    }

    if (g_sameErrorResetCount >= 5)
    {
        if (!g_resetLimitLogWritten)
        {
            AOILogger::Info(
                "RESET limit reached for " + errorCode +
                " (5 times). Waiting for a different error code."
            );
            g_resetLimitLogWritten = true;
        }

        g_resetLimitBlockedThisCheck = true;
        return false;
    }

    ++g_sameErrorResetCount;

    AOILogger::Info(
        "RESET count for " + errorCode + ": " +
        std::to_string(g_sameErrorResetCount) + "/5."
    );

    return true;
}

// ============================================================
// STRING CONVERSION
// ============================================================

std::wstring Utf8ToWide(const std::string& text)
{
    if (text.empty())
        return L"";

    int size = MultiByteToWideChar(
        CP_UTF8, 0,
        text.c_str(), -1,
        nullptr, 0
    );

    if (size <= 0)
        return L"";

    std::vector<wchar_t> buffer(size);

    MultiByteToWideChar(
        CP_UTF8, 0,
        text.c_str(), -1,
        buffer.data(), size
    );

    return std::wstring(buffer.data());
}

std::string WideToUtf8(const std::wstring& text)
{
    if (text.empty())
        return "";

    int size = WideCharToMultiByte(
        CP_UTF8, 0,
        text.c_str(), -1,
        nullptr, 0,
        nullptr, nullptr
    );

    if (size <= 0)
        return "";

    std::vector<char> buffer(size);

    WideCharToMultiByte(
        CP_UTF8, 0,
        text.c_str(), -1,
        buffer.data(), size,
        nullptr, nullptr
    );

    return std::string(buffer.data());
}

// ============================================================
// LOG SYSTEM - SAME AS SERVER
// ============================================================

void AppendLogToUI(const std::string& message)
{
    SYSTEMTIME st;
    GetLocalTime(&st);

    std::wstringstream stream;

    stream
        << std::setfill(L'0')
        << std::setw(2) << st.wHour << L":"
        << std::setw(2) << st.wMinute << L":"
        << std::setw(2) << st.wSecond
        << L"\n"
        << Utf8ToWide(message)
        << L"\n";

    std::wstring* logText =
        new std::wstring(stream.str());

    HWND window = g_mainWindow;

    if (window && IsWindow(window))
    {
        if (!PostMessageW(
            window,
            WM_APP_LOG,
            0,
            reinterpret_cast<LPARAM>(logText)))
        {
            delete logText;
        }
    }
    else
    {
        delete logText;
    }
}

// ============================================================
// COLORED LOG
// ============================================================

void AppendColoredText(
    const std::wstring& text,
    COLORREF color,
    LONG fontSize = 200)
{
    if (!g_logEdit || text.empty())
        return;

    LONG length = GetWindowTextLengthW(g_logEdit);

    SendMessageW(
        g_logEdit,
        EM_SETSEL,
        length,
        length
    );

    CHARFORMAT2W format{};

    format.cbSize = sizeof(format);

    format.dwMask =
        CFM_COLOR |
        CFM_FACE |
        CFM_SIZE;

    format.crTextColor = color;
    format.yHeight = fontSize;

    lstrcpynW(
        format.szFaceName,
        L"Segoe UI",
        LF_FACESIZE
    );

    SendMessageW(
        g_logEdit,
        EM_SETCHARFORMAT,
        SCF_SELECTION,
        reinterpret_cast<LPARAM>(&format)
    );

    SendMessageW(
        g_logEdit,
        EM_REPLACESEL,
        FALSE,
        reinterpret_cast<LPARAM>(text.c_str())
    );

    SendMessageW(
        g_logEdit,
        EM_SCROLLCARET,
        0, 0
    );
}

COLORREF GetLogMessageColor(
    const std::wstring& message)
{
    if (message.find(L"[ERROR]") != std::wstring::npos ||
        message.find(L"failed") != std::wstring::npos ||
        message.find(L"Failed") != std::wstring::npos)
    {
        return COLOR_RED;
    }

    if (message.find(L"[WARNING]") != std::wstring::npos)
        return COLOR_YELLOW;

    if (message.find(L"Connected to Server") != std::wstring::npos ||
        message.find(L"LAUNCH_OK") != std::wstring::npos)
    {
        return COLOR_BLUE;
    }

    return RGB(74, 222, 128);
}

void AppendLog(const std::wstring& text)
{
    if (!g_logEdit)
        return;

    size_t separator = text.find(L'\n');

    if (separator == std::wstring::npos)
    {
        AppendColoredText(text, COLOR_LOG_TIME);
        return;
    }

    std::wstring timestamp =
        text.substr(0, separator);

    std::wstring message =
        text.substr(separator + 1);

    while (!message.empty() &&
        (message.back() == L'\n' ||
            message.back() == L'\r'))
    {
        message.pop_back();
    }

    AppendColoredText(
        timestamp + L"\r\n",
        COLOR_LOG_TIME,
        160
    );

    AppendColoredText(
        message + L"\r\n\r\n",
        GetLogMessageColor(message),
        200
    );

    ShowScrollBar(g_logEdit, SB_VERT, FALSE);
    UpdateCustomScrollBar();
}

// ============================================================
// UI DRAWING HELPERS
// ============================================================

void DrawText(
    HDC hdc,
    const wchar_t* text,
    int x,
    int y,
    HFONT font,
    COLORREF color)
{
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, color);

    HFONT oldFont = static_cast<HFONT>(
        SelectObject(hdc, font)
        );

    TextOutW(
        hdc, x, y,
        text,
        static_cast<int>(lstrlenW(text))
    );

    SelectObject(hdc, oldFont);
}

void DrawRoundedRect(
    HDC hdc,
    int left,
    int top,
    int right,
    int bottom,
    int radius,
    COLORREF color)
{
    HBRUSH brush = CreateSolidBrush(color);

    HBRUSH oldBrush = static_cast<HBRUSH>(
        SelectObject(hdc, brush)
        );

    HPEN pen = CreatePen(PS_NULL, 0, color);

    HPEN oldPen = static_cast<HPEN>(
        SelectObject(hdc, pen)
        );

    RoundRect(
        hdc,
        left, top,
        right, bottom,
        radius, radius
    );

    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);

    DeleteObject(brush);
    DeleteObject(pen);
}

void DrawCircle(
    HDC hdc,
    int x,
    int y,
    int radius,
    COLORREF color)
{
    HBRUSH brush = CreateSolidBrush(color);

    HBRUSH oldBrush = static_cast<HBRUSH>(
        SelectObject(hdc, brush)
        );

    HPEN pen = CreatePen(PS_NULL, 0, color);

    HPEN oldPen = static_cast<HPEN>(
        SelectObject(hdc, pen)
        );

    Ellipse(
        hdc,
        x - radius,
        y - radius,
        x + radius,
        y + radius
    );

    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);

    DeleteObject(brush);
    DeleteObject(pen);
}

COLORREF BlendColor(
    COLORREF from,
    COLORREF to,
    float progress)
{
    if (progress < 0.0f)
        progress = 0.0f;

    if (progress > 1.0f)
        progress = 1.0f;

    int r = static_cast<int>(
        GetRValue(from) +
        (GetRValue(to) - GetRValue(from)) * progress
        );

    int g = static_cast<int>(
        GetGValue(from) +
        (GetGValue(to) - GetGValue(from)) * progress
        );

    int b = static_cast<int>(
        GetBValue(from) +
        (GetBValue(to) - GetBValue(from)) * progress
        );

    return RGB(r, g, b);
}

// ============================================================
// SWITCH ANIMATION
// ============================================================

void AnimateSwitch(bool turnOn)
{
    g_switchTarget = turnOn ? 1.0f : 0.0f;

    if (g_mainWindow)
    {
        SetTimer(
            g_mainWindow,
            SWITCH_TIMER_ID,
            SWITCH_TIMER_INTERVAL,
            nullptr
        );
    }
}

// ============================================================
// DRAW CLIENT UI
// ============================================================

void DrawClientUI(HDC hdc)
{
    RECT rect{
        0, 0,
        CLIENT_WIDTH,
        CLIENT_HEIGHT
    };

    FillRect(hdc, &rect, g_backgroundBrush);

    bool running = g_clientRunning.load();

    bool stopping =
        !running && g_workerActive.load();

    // --------------------------------------------------------
    // HEADER
    // --------------------------------------------------------

    DrawText(
        hdc,
        L"AOI CLIENT",
        12, 14,
        g_fontTitle,
        COLOR_TEXT
    );

    DrawRoundedRect(
        hdc,
        365, 12,
        468, 30,
        12,
        running
        ? COLOR_GREEN_LIGHT
        : RGB(243, 244, 246)
    );

    SetBkMode(hdc, TRANSPARENT);

    SetTextColor(
        hdc,
        running ? COLOR_GREEN : COLOR_MUTED
    );

    HFONT oldFont = static_cast<HFONT>(
        SelectObject(hdc, g_fontSmall)
        );

    RECT badgeRect{ 365, 12, 468, 30 };

    DrawTextW(
        hdc,
        running ? L"CLIENT ON" : L"CLIENT OFF",
        -1,
        &badgeRect,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE
    );

    SelectObject(hdc, oldFont);

    // --------------------------------------------------------
    // HEADER SEPARATOR
    // --------------------------------------------------------

    HPEN separatorPen = CreatePen(
        PS_SOLID,
        1,
        COLOR_SEPARATOR
    );

    HPEN oldPen = static_cast<HPEN>(
        SelectObject(hdc, separatorPen)
        );

    MoveToEx(hdc, 12, 44, nullptr);
    LineTo(hdc, 468, 44);

    SelectObject(hdc, oldPen);

    // --------------------------------------------------------
    // STATUS
    // --------------------------------------------------------

    DrawText(
        hdc,
        L"Status",
        20, 62,
        g_fontNormal,
        RGB(55, 65, 81)
    );

    COLORREF statusColor =
        running ? COLOR_GREEN :
        stopping ? COLOR_YELLOW :
        COLOR_MUTED;

    DrawCircle(
        hdc,
        425, 72,
        4,
        statusColor
    );

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, statusColor);

    oldFont = static_cast<HFONT>(
        SelectObject(hdc, g_fontNormal)
        );

    RECT statusRect{ 435, 60, 468, 84 };

    DrawTextW(
        hdc,
        running ? L"ON" :
        stopping ? L"..." :
        L"OFF",
        -1,
        &statusRect,
        DT_RIGHT | DT_VCENTER | DT_SINGLELINE
    );

    SelectObject(hdc, oldFont);

    // --------------------------------------------------------
    // SERVER IP
    // --------------------------------------------------------

    DrawText(
        hdc,
        L"Server IP:",
        20, 98,
        g_fontNormal,
        RGB(55, 65, 81)
    );

    // Rounded border for the borderless Server IP edit.
    // Draw behind the edit control; keep the log and switch unchanged.
    bool ipFocused = g_ipEdit && GetFocus() == g_ipEdit;
    COLORREF ipBorder = running ? RGB(203, 213, 225) :
        ipFocused ? RGB(59, 130, 246) : RGB(203, 213, 225);
    DrawRoundedRect(hdc, 95, 89, 355, 123, 10, ipBorder);
    DrawRoundedRect(hdc, 96, 90, 354, 122, 8, RGB(255, 255, 255));

    // --------------------------------------------------------
    // ANIMATED SWITCH
    // --------------------------------------------------------

    COLORREF switchColor = BlendColor(
        RGB(209, 213, 219),
        COLOR_GREEN,
        g_switchProgress
    );

    DrawRoundedRect(
        hdc,
        420, 94,
        468, 116,
        22,
        switchColor
    );

    int knobX = static_cast<int>(
        432 + (456 - 432) * g_switchProgress
        );

    DrawCircle(
        hdc,
        knobX,
        105,
        8,
        RGB(255, 255, 255)
    );

    // --------------------------------------------------------
    // SECOND SEPARATOR
    // --------------------------------------------------------

    oldPen = static_cast<HPEN>(
        SelectObject(hdc, separatorPen)
        );

    MoveToEx(hdc, 12, 132, nullptr);
    LineTo(hdc, 468, 132);

    SelectObject(hdc, oldPen);
    DeleteObject(separatorPen);

    // --------------------------------------------------------
    // LOG TITLE
    // --------------------------------------------------------

    DrawText(
        hdc,
        L"Logs",
        12, 143,
        g_fontNormal,
        COLOR_TEXT
    );

    // --------------------------------------------------------
    // LOG BACKGROUND
    // --------------------------------------------------------

    DrawRoundedRect(
        hdc,
        12, 166,
        468, 311,
        14,
        COLOR_LOG_BACKGROUND
    );

    // --------------------------------------------------------
    // FOOTER
    // --------------------------------------------------------

    oldFont = static_cast<HFONT>(
        SelectObject(hdc, g_fontSmall)
        );

    const wchar_t* footerText =
        L"Copyright by Sbtxh";

    SIZE footerSize{};

    GetTextExtentPoint32W(
        hdc,
        footerText,
        static_cast<int>(wcslen(footerText)),
        &footerSize
    );

    int footerX =
        (CLIENT_WIDTH - footerSize.cx) / 2;

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(150, 150, 150));

    TextOutW(
        hdc,
        footerX,
        317,
        footerText,
        static_cast<int>(wcslen(footerText))
    );

    SelectObject(hdc, oldFont);
}

// ============================================================
// CONNECT TO SERVER
// ============================================================

SOCKET ConnectToServer(const std::string& serverIP)
{
    SOCKET sock = socket(
        AF_INET,
        SOCK_STREAM,
        IPPROTO_TCP
    );

    if (sock == INVALID_SOCKET)
    {
        AOILogger::Error("Cannot create socket.");
        return INVALID_SOCKET;
    }

    g_activeSocket = sock;

    sockaddr_in serverAddress{};

    serverAddress.sin_family = AF_INET;

    serverAddress.sin_port =
        htons(AOIConfig::SERVER_PORT);

    if (inet_pton(
        AF_INET,
        serverIP.c_str(),
        &serverAddress.sin_addr
    ) != 1)
    {
        AOILogger::Error("Invalid Server IP address.");

        g_activeSocket = INVALID_SOCKET;
        closesocket(sock);

        return INVALID_SOCKET;
    }

    AOILogger::Info(
        "Connecting to Server: " + serverIP
    );

    if (connect(
        sock,
        reinterpret_cast<sockaddr*>(&serverAddress),
        sizeof(serverAddress)
    ) == SOCKET_ERROR)
    {
        AOILogger::Error("Cannot connect to Server.");

        g_activeSocket = INVALID_SOCKET;
        closesocket(sock);

        return INVALID_SOCKET;
    }

    if (!g_clientRunning)
    {
        shutdown(sock, SD_BOTH);

        g_activeSocket = INVALID_SOCKET;
        closesocket(sock);

        return INVALID_SOCKET;
    }

    AOILogger::Info("Connected to Server.");

    return sock;
}

// ============================================================
// SERVER RESPONSE THREAD
// ============================================================

void ServerReceiverThread(SOCKET sock)
{
    std::string response;

    if (AOINetwork::ReceiveLine(sock, response))
    {
        {
            std::lock_guard<std::mutex> lock(
                g_responseMutex
            );

            g_serverResponse = response;
        }

        g_responseReceived = true;

        AOILogger::Info(
            "Server response received: " + response
        );
    }
    else
    {
        if (g_clientRunning)
        {
            AOILogger::Error(
                "Server connection closed without response."
            );
        }
    }

    g_receiverFinished = true;
}

// ============================================================
// ADDITIONAL POPUP MONITORING
// ============================================================

bool MonitorAdditionalPopups()
{
    if (!g_clientRunning)
        return false;

    g_resetLimitBlockedThisCheck = false;

    if (AOIReset::ClickReset(
        true,
        ShouldAllowResetForError))
    {
        AOILogger::Info(
            "Additional popup detected. RESET clicked."
        );

        Sleep(AOIConfig::POPUP_CLICK_COOLDOWN_MS);

        return true;
    }

    // Popup đã bị chặn do vượt giới hạn: vẫn phải hoãn START,
    // không được xem như màn hình đã sạch popup.
    if (g_resetLimitBlockedThisCheck)
        return true;

    return false;
}

// ============================================================
// WAIT FOR LAUNCHER
// ============================================================

bool WaitForLauncherWhileMonitoring()
{
    AOILogger::Info(
        "Waiting for Launcher: " +
        std::to_string(AOIConfig::LAUNCH_WAIT_SECONDS) +
        " seconds."
    );

    const ULONGLONG startTime = GetTickCount64();

    const ULONGLONG waitTime =
        static_cast<ULONGLONG>(
            AOIConfig::LAUNCH_WAIT_SECONDS
            ) * 1000ULL;

    while (
        g_clientRunning &&
        GetTickCount64() - startTime < waitTime)
    {
        MonitorAdditionalPopups();

        Sleep(AOIConfig::CLIENT_MONITOR_INTERVAL_MS);
    }

    if (!g_clientRunning)
        return false;

    AOILogger::Info(
        "Launcher waiting period completed."
    );

    return true;
}

// ============================================================
// CLOSE SERVER CONNECTION
// ============================================================

void CloseServerConnection(
    SOCKET& sock,
    std::thread& receiverThread)
{
    if (receiverThread.joinable())
        receiverThread.join();

    if (sock != INVALID_SOCKET)
    {
        SOCKET expected = sock;

        g_activeSocket.compare_exchange_strong(
            expected,
            INVALID_SOCKET
        );

        closesocket(sock);
        sock = INVALID_SOCKET;
    }
}

// ============================================================
// CLIENT WORKER
// ============================================================

void ClientWorker(const std::string serverIP)
{
    WSADATA wsaData{};

    if (WSAStartup(
        MAKEWORD(2, 2),
        &wsaData
    ) != 0)
    {
        AOILogger::Error("WSAStartup failed.");

        g_clientRunning = false;
        g_workerActive = false;

        PostMessageW(
            g_mainWindow,
            WM_APP_WORKER_STOPPED,
            0, 0
        );

        return;
    }

    AOILogger::Info("AOI Recovery Client started.");
    AOILogger::Info("Monitoring AOI popups...");

    bool recoveryCycleActive = false;
    bool launchWaitCompleted = false;
    bool startPending = false;

    g_lastResetErrorCode.clear();
    g_sameErrorResetCount = 0;
    g_resetLimitLogWritten = false;
    g_resetLimitBlockedThisCheck = false;

    SOCKET serverSocket = INVALID_SOCKET;

    std::thread receiverThread;

    while (g_clientRunning)
    {
        // ====================================================
        // STATE 1: NORMAL MONITORING
        // ====================================================

        if (!recoveryCycleActive)
        {
            if (AOIReset::ClickReset(
                true,
                ShouldAllowResetForError))
            {
                if (!g_clientRunning)
                    break;

                AOILogger::Info("Allowed error detected.");

                AOILogger::Info(
                    "First popup RESET clicked."
                );

                recoveryCycleActive = true;

                Sleep(AOIConfig::POPUP_CLICK_COOLDOWN_MS);

                if (!g_clientRunning)
                    break;

                serverSocket = ConnectToServer(serverIP);

                if (serverSocket == INVALID_SOCKET)
                {
                    if (g_clientRunning)
                    {
                        AOILogger::Error(
                            "Cannot contact Server. "
                            "Starting a new monitoring cycle."
                        );
                    }

                    recoveryCycleActive = false;
                    launchWaitCompleted = false;
                    startPending = false;

                    continue;
                }

                if (!AOINetwork::SendLine(
                    serverSocket,
                    "RECOVER"))
                {
                    AOILogger::Error(
                        "Failed to send RECOVER."
                    );

                    closesocket(serverSocket);

                    serverSocket = INVALID_SOCKET;
                    g_activeSocket = INVALID_SOCKET;

                    recoveryCycleActive = false;
                    launchWaitCompleted = false;
                    startPending = false;

                    continue;
                }

                AOILogger::Info(
                    "RECOVER sent to Server."
                );

                g_responseReceived = false;
                g_receiverFinished = false;

                {
                    std::lock_guard<std::mutex> lock(
                        g_responseMutex
                    );

                    g_serverResponse.clear();
                }

                receiverThread = std::thread(
                    ServerReceiverThread,
                    serverSocket
                );
            }
        }

        // ====================================================
        // STATE 2: RECOVERY ACTIVE
        // ====================================================

        else
        {
            bool additionalPopupHandled = false;

            if (!g_responseReceived && !g_receiverFinished)
            {
                additionalPopupHandled =
                    MonitorAdditionalPopups();
            }

            if (!g_clientRunning)
                break;

            // ------------------------------------------------
            // SERVER RESPONSE
            // ------------------------------------------------

            if (g_responseReceived && !launchWaitCompleted)
            {
                std::string response;

                {
                    std::lock_guard<std::mutex> lock(
                        g_responseMutex
                    );

                    response = g_serverResponse;
                }

                CloseServerConnection(
                    serverSocket,
                    receiverThread
                );

                if (response == "LAUNCH_OK")
                {
                    AOILogger::Info(
                        "AOI Launcher launched successfully."
                    );

                    if (!WaitForLauncherWhileMonitoring())
                        break;

                    launchWaitCompleted = true;
                    startPending = true;

                    AOILogger::Info(
                        "Launcher ready. Preparing F4X START."
                    );
                }
                else if (response == "RECOVERY_FAILED")
                {
                    AOILogger::Error(
                        "Server recovery failed. "
                        "Starting a new monitoring cycle."
                    );

                    startPending = false;
                    recoveryCycleActive = false;
                    launchWaitCompleted = false;
                }
                else
                {
                    AOILogger::Error(
                        "Unexpected Server response: " +
                        response
                    );

                    startPending = false;
                    recoveryCycleActive = false;
                    launchWaitCompleted = false;
                }
            }

            // ------------------------------------------------
            // SERVER DISCONNECTED
            // ------------------------------------------------

            else if (
                !g_responseReceived &&
                g_receiverFinished &&
                !launchWaitCompleted)
            {
                AOILogger::Error(
                    "Server disconnected without a response."
                );

                CloseServerConnection(
                    serverSocket,
                    receiverThread
                );

                startPending = false;
                recoveryCycleActive = false;
                launchWaitCompleted = false;

                AOILogger::Info(
                    "Recovery cycle reset."
                );
            }

            // ------------------------------------------------
            // F4X START
            // ------------------------------------------------

            if (launchWaitCompleted && startPending)
            {
                if (!additionalPopupHandled)
                {
                    additionalPopupHandled =
                        MonitorAdditionalPopups();
                }

                if (!g_clientRunning)
                    break;

                if (additionalPopupHandled)
                {
                    // Không ghi log lặp khi popup bị giữ lại do vượt giới hạn.
                    if (!g_resetLimitBlockedThisCheck)
                    {
                        AOILogger::Info(
                            "Popup handled. START postponed."
                        );
                    }
                }
                else
                {
                    if (F4XAutomation::ClickStart())
                    {
                        AOILogger::Info(
                            "F4X START button clicked successfully."
                        );

                        startPending = false;
                        recoveryCycleActive = false;
                        launchWaitCompleted = false;

                        AOILogger::Info(
                            "Recovery cycle completed. "
                            "Starting a new monitoring cycle."
                        );
                    }
                    else
                    {
                        AOILogger::Error(
                            "F4X START click failed. "
                            "Starting a new monitoring cycle."
                        );

                        startPending = false;
                        recoveryCycleActive = false;
                        launchWaitCompleted = false;
                    }
                }
            }
        }

        Sleep(AOIConfig::CLIENT_MONITOR_INTERVAL_MS);
    }

    // ========================================================
    // CLEANUP
    // ========================================================

    if (serverSocket != INVALID_SOCKET)
    {
        shutdown(serverSocket, SD_BOTH);

        CloseServerConnection(
            serverSocket,
            receiverThread
        );
    }
    else if (receiverThread.joinable())
    {
        receiverThread.join();
    }

    g_activeSocket = INVALID_SOCKET;

    WSACleanup();

    AOILogger::Info("AOI Recovery Client stopped.");

    g_clientRunning = false;
    g_workerActive = false;

    PostMessageW(
        g_mainWindow,
        WM_APP_WORKER_STOPPED,
        0, 0
    );
}

// ============================================================
// START CLIENT
// ============================================================

void StartClient()
{
    if (g_workerActive)
        return;

    if (g_workerThread.joinable())
        g_workerThread.join();

    int length = GetWindowTextLengthW(g_ipEdit);

    std::vector<wchar_t> buffer(length + 1);

    GetWindowTextW(
        g_ipEdit,
        buffer.data(),
        length + 1
    );

    std::wstring ipWide(buffer.data());

    if (ipWide.empty())
    {
        ipWide = L"1.1.1.1";

        SetWindowTextW(
            g_ipEdit,
            ipWide.c_str()
        );
    }

    std::string serverIP = WideToUtf8(ipWide);

    g_responseReceived = false;
    g_receiverFinished = false;

    {
        std::lock_guard<std::mutex> lock(
            g_responseMutex
        );

        g_serverResponse.clear();
    }

    g_clientRunning = true;
    g_workerActive = true;

    EnableWindow(g_ipEdit, FALSE);

    AnimateSwitch(true);

    InvalidateRect(g_mainWindow, nullptr, FALSE);

    g_workerThread = std::thread(
        ClientWorker,
        serverIP
    );
}

// ============================================================
// STOP CLIENT
// ============================================================

void StopClient()
{
    if (!g_workerActive)
        return;

    g_clientRunning = false;

    SOCKET sock = g_activeSocket.load();

    if (sock != INVALID_SOCKET)
    {
        shutdown(sock, SD_BOTH);
    }

    AnimateSwitch(false);

    InvalidateRect(g_mainWindow, nullptr, FALSE);
}


int GetLogTotalLines()
{
    if (!g_logEdit)
        return 0;

    return static_cast<int>(
        SendMessageW(g_logEdit, EM_GETLINECOUNT, 0, 0)
        );
}

int GetLogVisibleLines()
{
    if (!g_logEdit)
        return 1;

    RECT rc{};
    SendMessageW(
        g_logEdit,
        EM_GETRECT,
        0,
        reinterpret_cast<LPARAM>(&rc)
    );

    HFONT hFont = reinterpret_cast<HFONT>(
        SendMessageW(g_logEdit, WM_GETFONT, 0, 0)
        );

    HDC hdc = GetDC(g_logEdit);

    if (!hdc)
        return 1;

    HFONT oldFont = nullptr;

    if (hFont)
        oldFont = static_cast<HFONT>(SelectObject(hdc, hFont));

    TEXTMETRICW tm{};
    GetTextMetricsW(hdc, &tm);

    if (oldFont)
        SelectObject(hdc, oldFont);

    ReleaseDC(g_logEdit, hdc);

    int lineHeight = tm.tmHeight + tm.tmExternalLeading;

    if (lineHeight <= 0)
        return 1;

    int textHeight = rc.bottom - rc.top;

    int visibleLines = textHeight / lineHeight;

    if (visibleLines < 1)
        visibleLines = 1;

    return visibleLines;
}

int GetLogFirstVisibleLine()
{
    if (!g_logEdit)
        return 0;

    return static_cast<int>(
        SendMessageW(g_logEdit, EM_GETFIRSTVISIBLELINE, 0, 0)
        );
}

RECT GetCustomThumbRect(HWND hwnd)
{
    RECT rc{};
    GetClientRect(hwnd, &rc);

    RECT thumb{};

    int height = rc.bottom - rc.top;
    int trackHeight = height - 8;

    if (trackHeight <= 0)
        return thumb;

    int totalLines = GetLogTotalLines();
    int visibleLines = GetLogVisibleLines();

    if (totalLines <= visibleLines)
        return thumb;

    int maxPosition = totalLines - visibleLines;

    int thumbHeight =
        (trackHeight * visibleLines) / totalLines;

    if (thumbHeight < SCROLLBAR_MIN_THUMB)
        thumbHeight = SCROLLBAR_MIN_THUMB;

    if (thumbHeight > trackHeight)
        thumbHeight = trackHeight;

    int available = trackHeight - thumbHeight;

    int position = GetLogFirstVisibleLine();

    if (position < 0)
        position = 0;

    if (position > maxPosition)
        position = maxPosition;

    int thumbTop = 4;

    if (maxPosition > 0)
    {
        thumbTop +=
            (available * position) / maxPosition;
    }

    thumb.left =
        (rc.right - SCROLLBAR_THUMB_WIDTH) / 2;

    thumb.right =
        thumb.left + SCROLLBAR_THUMB_WIDTH;

    thumb.top = thumbTop;
    thumb.bottom = thumbTop + thumbHeight;

    return thumb;
}

void ScrollToPosition(int position)
{
    if (!g_logEdit)
        return;

    int total = GetLogTotalLines();
    int visible = GetLogVisibleLines();

    int maxPosition = total - visible;

    if (maxPosition < 0)
        maxPosition = 0;

    if (position < 0)
        position = 0;

    if (position > maxPosition)
        position = maxPosition;

    int current = GetLogFirstVisibleLine();

    int delta = position - current;

    if (delta != 0)
    {
        SendMessageW(
            g_logEdit,
            EM_LINESCROLL,
            0,
            delta
        );
    }

    if (g_customScrollBar)
    {
        InvalidateRect(
            g_customScrollBar,
            nullptr,
            FALSE
        );
    }
}

void UpdateCustomScrollBar()
{
    if (!g_customScrollBar || !g_logEdit)
        return;

    SCROLLINFO si{};
    si.cbSize = sizeof(si);
    si.fMask = SIF_ALL;

    GetScrollInfo(g_logEdit, SB_VERT, &si);

    int totalRange = si.nMax - si.nMin + 1;

    bool needed =
        totalRange > static_cast<int>(si.nPage);

    ShowWindow(
        g_customScrollBar,
        needed ? SW_SHOW : SW_HIDE
    );

    ShowScrollBar(g_logEdit, SB_VERT, FALSE);

    InvalidateRect(
        g_customScrollBar,
        nullptr,
        FALSE
    );
}

void HandleLogMouseWheel(WPARAM wParam)
{
    if (!g_logEdit)
        return;

    int delta = GET_WHEEL_DELTA_WPARAM(wParam);

    if (delta == 0)
        return;

    int lines = 3;

    int current = GetLogFirstVisibleLine();

    int direction = delta > 0 ? -1 : 1;

    int steps = abs(delta) / WHEEL_DELTA;

    if (steps < 1)
        steps = 1;

    ScrollToPosition(
        current + direction * lines * steps
    );

    UpdateCustomScrollBar();
}

LRESULT CALLBACK CustomScrollBarProc(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    static bool hovered = false;

    switch (message)
    {
    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
    {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);

        RECT rc{};
        GetClientRect(hwnd, &rc);

        HBRUSH background =
            CreateSolidBrush(SCROLL_TRACK_COLOR);

        FillRect(hdc, &rc, background);
        DeleteObject(background);

        RECT thumb = GetCustomThumbRect(hwnd);

        if (thumb.bottom > thumb.top)
        {
            COLORREF color =
                g_scrollDragging
                ? SCROLL_THUMB_DRAG
                : hovered
                ? SCROLL_THUMB_HOVER
                : SCROLL_THUMB_COLOR;

            HBRUSH brush = CreateSolidBrush(color);
            HPEN pen = CreatePen(PS_NULL, 0, color);

            HBRUSH oldBrush =
                (HBRUSH)SelectObject(hdc, brush);

            HPEN oldPen =
                (HPEN)SelectObject(hdc, pen);

            RoundRect(
                hdc,
                thumb.left,
                thumb.top,
                thumb.right,
                thumb.bottom,
                SCROLLBAR_THUMB_WIDTH,
                SCROLLBAR_THUMB_WIDTH
            );

            SelectObject(hdc, oldBrush);
            SelectObject(hdc, oldPen);

            DeleteObject(brush);
            DeleteObject(pen);
        }

        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE:
    {
        if (g_scrollDragging)
        {
            RECT rc{};
            GetClientRect(hwnd, &rc);

            RECT thumb = GetCustomThumbRect(hwnd);

            int y = GET_Y_LPARAM(lParam);

            int thumbHeight =
                thumb.bottom - thumb.top;

            int trackHeight =
                rc.bottom - rc.top - 8;

            int available =
                trackHeight - thumbHeight;

            int totalLines = GetLogTotalLines();
            int visibleLines = GetLogVisibleLines();

            int maxPosition =
                totalLines - visibleLines;

            if (maxPosition < 0)
                maxPosition = 0;

            if (available > 0 && maxPosition > 0)
            {
                int newTop =
                    y - g_scrollDragOffset - 4;

                if (newTop < 0)
                    newTop = 0;

                if (newTop > available)
                    newTop = available;

                int position =
                    (newTop * maxPosition) / available;

                ScrollToPosition(position);
            }

            return 0;
        }

        if (!hovered)
        {
            hovered = true;

            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;

            TrackMouseEvent(&tme);

            InvalidateRect(hwnd, nullptr, FALSE);
        }

        return 0;
    }

    case WM_MOUSELEAVE:
    {
        hovered = false;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_LBUTTONDOWN:
    {
        SetFocus(g_logEdit);

        RECT thumb = GetCustomThumbRect(hwnd);

        int y = GET_Y_LPARAM(lParam);

        if (y >= thumb.top && y <= thumb.bottom)
        {
            g_scrollDragging = true;
            g_scrollDragOffset = y - thumb.top;

            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        else
        {
            int visibleLines = GetLogVisibleLines();
            int currentPosition = GetLogFirstVisibleLine();

            if (y < thumb.top)
            {
                ScrollToPosition(
                    currentPosition - visibleLines
                );
            }
            else
            {
                ScrollToPosition(
                    currentPosition + visibleLines
                );
            }

            UpdateCustomScrollBar();
        }

        return 0;
    }

    case WM_LBUTTONUP:
    {
        if (g_scrollDragging)
        {
            g_scrollDragging = false;

            ReleaseCapture();

            InvalidateRect(hwnd, nullptr, FALSE);
            UpdateCustomScrollBar();
        }

        return 0;
    }

    case WM_CAPTURECHANGED:
    {
        g_scrollDragging = false;

        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_MOUSEWHEEL:
    {
        HandleLogMouseWheel(wParam);
        return 0;
    }
    }

    return DefWindowProcW(
        hwnd,
        message,
        wParam,
        lParam
    );
}

bool RegisterCustomScrollBar(HINSTANCE instance)
{
    WNDCLASSW wc{};

    wc.lpfnWndProc = CustomScrollBarProc;
    wc.hInstance = instance;
    wc.lpszClassName = CUSTOM_SCROLLBAR_CLASS;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;

    if (RegisterClassW(&wc))
        return true;

    return GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

LRESULT CALLBACK LogEditSubclassProc(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam,
    UINT_PTR uIdSubclass,
    DWORD_PTR dwRefData)
{
    switch (message)
    {
    case WM_MOUSEWHEEL:
    {
        HandleLogMouseWheel(wParam);
        return 0;
    }

    case WM_NCDESTROY:
    {
        RemoveWindowSubclass(
            hwnd,
            LogEditSubclassProc,
            uIdSubclass
        );

        break;
    }
    }

    return DefSubclassProc(
        hwnd,
        message,
        wParam,
        lParam
    );
}

// ============================================================
// WINDOW PROCEDURE
// ============================================================

LRESULT CALLBACK WindowProc(
    HWND hwnd,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
    {
        g_mainWindow = hwnd;

        g_fontNormal = CreateFontW(
            -14, 0, 0, 0,
            FW_NORMAL,
            FALSE, FALSE, FALSE,
            DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE,
            L"Segoe UI"
        );

        g_fontTitle = CreateFontW(
            -16, 0, 0, 0,
            FW_SEMIBOLD,
            FALSE, FALSE, FALSE,
            DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE,
            L"Segoe UI"
        );

        g_fontSmall = CreateFontW(
            -10, 0, 0, 0,
            FW_NORMAL,
            FALSE, FALSE, FALSE,
            DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE,
            L"Segoe UI"
        );

        g_backgroundBrush =
            CreateSolidBrush(UI_COLOR_BACKGROUND);

        g_editBrush =
            CreateSolidBrush(RGB(255, 255, 255));

        // ------------------------------------------------
        // SERVER IP INPUT
        // ------------------------------------------------

        g_ipEdit = CreateWindowExW(
            0,
            L"EDIT",
            L"1.1.1.1",
            WS_CHILD |
            WS_VISIBLE |
            WS_TABSTOP |
            ES_AUTOHSCROLL,
            101, 96,
            248, 20,
            hwnd,
            reinterpret_cast<HMENU>(IDC_IP_EDIT),
            GetModuleHandleW(nullptr),
            nullptr
        );

        SendMessageW(
            g_ipEdit,
            WM_SETFONT,
            reinterpret_cast<WPARAM>(g_fontNormal),
            TRUE
        );

        // ------------------------------------------------
        // LOG WINDOW
        // ------------------------------------------------

        g_logEdit = CreateWindowExW(
            0,
            MSFTEDIT_CLASS,
            L"",
            WS_CHILD |
            WS_VISIBLE |
            ES_MULTILINE |
            ES_AUTOVSCROLL |
            ES_READONLY |
            ES_NOHIDESEL,
            16, 170, 431, 137,
            hwnd,
            reinterpret_cast<HMENU>(IDC_LOG_EDIT),
            GetModuleHandleW(nullptr),
            nullptr
        );

        if (g_logEdit)
        {
            SetWindowSubclass(
                g_logEdit,
                LogEditSubclassProc,
                1,
                0
            );
        }

        g_customScrollBar = CreateWindowExW(
            0,
            CUSTOM_SCROLLBAR_CLASS,
            L"",
            WS_CHILD | WS_VISIBLE,
            447, 170,
            SCROLLBAR_WIDTH, 137,
            hwnd,
            nullptr,
            GetModuleHandleW(nullptr),
            nullptr
        );

        ShowScrollBar(g_logEdit, SB_VERT, FALSE);

        SetWindowPos(
            g_customScrollBar,
            HWND_TOP,
            447, 170,
            SCROLLBAR_WIDTH, 137,
            SWP_SHOWWINDOW
        );

        if (g_logEdit)
        {
            ShowScrollBar(g_logEdit, SB_VERT, FALSE);

            SendMessageW(
                g_logEdit,
                WM_SETFONT,
                reinterpret_cast<WPARAM>(g_fontNormal),
                TRUE
            );

            SendMessageW(
                g_logEdit,
                EM_SETBKGNDCOLOR,
                0,
                COLOR_LOG_BACKGROUND
            );

            SendMessageW(
                g_logEdit,
                EM_SETMARGINS,
                EC_LEFTMARGIN | EC_RIGHTMARGIN,
                MAKELONG(10, 10)
            );
        }

        AOILogger::SetCallback(AppendLogToUI);

        AppendLogToUI(
            "[INFO] AOI Recovery Client UI initialized."
        );

        AppendLogToUI(
            "[INFO] Client is currently OFF."
        );

        return 0;
    }

    // ----------------------------------------------------
    // EDIT COLOR
    // ----------------------------------------------------

    case WM_CTLCOLOREDIT:
    {
        HDC hdc = reinterpret_cast<HDC>(wParam);

        SetTextColor(hdc, COLOR_TEXT);
        SetBkColor(hdc, RGB(255, 255, 255));

        return reinterpret_cast<LRESULT>(g_editBrush);
    }

    // ----------------------------------------------------
    // ANIMATION TIMER
    // ----------------------------------------------------

    case WM_TIMER:
    {
        if (wParam == SWITCH_TIMER_ID)
        {
            float difference =
                g_switchTarget - g_switchProgress;

            if (difference > -0.015f &&
                difference < 0.015f)
            {
                g_switchProgress = g_switchTarget;

                KillTimer(hwnd, SWITCH_TIMER_ID);
            }
            else
            {
                g_switchProgress += difference * 0.35f;
            }

            RECT switchRect{ 415, 88, 473, 123 };

            InvalidateRect(
                hwnd,
                &switchRect,
                FALSE
            );
        }

        return 0;
    }

    // ----------------------------------------------------
    // DOUBLE BUFFERED PAINT
    // ----------------------------------------------------

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
    {
        PAINTSTRUCT ps{};

        HDC hdc = BeginPaint(hwnd, &ps);

        RECT clientRect{};
        GetClientRect(hwnd, &clientRect);

        int width =
            clientRect.right - clientRect.left;

        int height =
            clientRect.bottom - clientRect.top;

        HDC memoryDC = CreateCompatibleDC(hdc);

        HBITMAP memoryBitmap =
            CreateCompatibleBitmap(
                hdc,
                width,
                height
            );

        if (memoryDC && memoryBitmap)
        {
            HBITMAP oldBitmap =
                static_cast<HBITMAP>(
                    SelectObject(memoryDC, memoryBitmap)
                    );

            DrawClientUI(memoryDC);

            BitBlt(
                hdc,
                0, 0,
                width, height,
                memoryDC,
                0, 0,
                SRCCOPY
            );

            SelectObject(memoryDC, oldBitmap);
        }
        else
        {
            DrawClientUI(hdc);
        }

        if (memoryBitmap)
            DeleteObject(memoryBitmap);

        if (memoryDC)
            DeleteDC(memoryDC);

        EndPaint(hwnd, &ps);

        return 0;
    }

    // ----------------------------------------------------
    // SWITCH CLICK
    // ----------------------------------------------------

    case WM_LBUTTONUP:
    {
        int x = LOWORD(lParam);
        int y = HIWORD(lParam);

        if (x >= 416 && x <= 472 &&
            y >= 88 && y <= 122)
        {
            if (g_clientRunning.load())
            {
                StopClient();
            }
            else if (!g_workerActive.load())
            {
                StartClient();
            }

            InvalidateRect(hwnd, nullptr, FALSE);
        }

        return 0;
    }

    // ----------------------------------------------------
    // LOG MESSAGE
    // ----------------------------------------------------

    case WM_APP_LOG:
    {
        std::wstring* text =
            reinterpret_cast<std::wstring*>(lParam);

        if (text)
        {
            AppendLog(*text);
            delete text;
        }

        return 0;
    }

    // ----------------------------------------------------
    // WORKER STOPPED
    // ----------------------------------------------------

    case WM_APP_WORKER_STOPPED:
    {
        if (g_workerThread.joinable())
            g_workerThread.join();

        EnableWindow(g_ipEdit, TRUE);

        AnimateSwitch(false);

        InvalidateRect(hwnd, nullptr, FALSE);

        return 0;
    }

    // ----------------------------------------------------
    // MOUSE WHEEL
    // ----------------------------------------------------

    case WM_MOUSEWHEEL:
    {
        HandleLogMouseWheel(wParam);
        return 0;
    }

    // ----------------------------------------------------
    // DESTROY
    // ----------------------------------------------------

    case WM_DESTROY:
    {
        KillTimer(hwnd, SWITCH_TIMER_ID);

        StopClient();

        if (g_workerThread.joinable())
            g_workerThread.join();

        AOILogger::SetCallback(nullptr);

        g_mainWindow = nullptr;

        if (g_fontNormal)
            DeleteObject(g_fontNormal);

        if (g_fontTitle)
            DeleteObject(g_fontTitle);

        if (g_fontSmall)
            DeleteObject(g_fontSmall);

        if (g_backgroundBrush)
            DeleteObject(g_backgroundBrush);

        if (g_editBrush)
            DeleteObject(g_editBrush);

        if (g_customScrollBar)
        {
            DestroyWindow(g_customScrollBar);
            g_customScrollBar = nullptr;
        }

        PostQuitMessage(0);

        return 0;
    }

    case WM_COMMAND:
    {
        if (LOWORD(wParam) == IDC_IP_EDIT &&
            (HIWORD(wParam) == EN_SETFOCUS ||
                HIWORD(wParam) == EN_KILLFOCUS))
        {
            RECT ipBorder{ 94, 88, 356, 124 };
            InvalidateRect(hwnd, &ipBorder, FALSE);
            return 0;
        }

        if (LOWORD(wParam) == IDC_LOG_EDIT &&
            HIWORD(wParam) == EN_VSCROLL)
        {
            UpdateCustomScrollBar();
            return 0;
        }

        break;
    }
    }

    return DefWindowProcW(
        hwnd,
        message,
        wParam,
        lParam
    );
}

// ============================================================
// WINDOWS ENTRY POINT
// ============================================================

int WINAPI wWinMain(
    HINSTANCE hInstance,
    HINSTANCE,
    PWSTR,
    int nCmdShow)
{
    g_richEditModule = LoadLibraryW(L"Msftedit.dll");

    if (!g_richEditModule)
    {
        MessageBoxW(
            nullptr,
            L"Cannot load Msftedit.dll",
            L"AOI Recovery Client",
            MB_ICONERROR
        );

        return 1;
    }

    if (!RegisterCustomScrollBar(hInstance))
    {
        MessageBoxW(
            nullptr,
            L"Cannot register Custom Scrollbar.",
            L"AOI Recovery",
            MB_ICONERROR
        );

        FreeLibrary(g_richEditModule);
        return 1;
    }

    const wchar_t CLASS_NAME[] =
        L"AOIRecoveryClientWindow";

    WNDCLASSW wc{};

    wc.lpfnWndProc = WindowProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = CLASS_NAME;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;

    wc.hIcon = LoadIconW(
        hInstance,
        MAKEINTRESOURCEW(101)
    );

    if (!RegisterClassW(&wc))
    {
        FreeLibrary(g_richEditModule);
        return 1;
    }

    RECT rect{
        0, 0,
        CLIENT_WIDTH,
        CLIENT_HEIGHT
    };

    DWORD windowStyle =
        WS_OVERLAPPED |
        WS_CAPTION |
        WS_SYSMENU |
        WS_MINIMIZEBOX;

    AdjustWindowRect(
        &rect,
        windowStyle,
        FALSE
    );

    HWND hwnd = CreateWindowExW(
        0,
        CLASS_NAME,
        L"AOI Client",
        windowStyle,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        rect.right - rect.left,
        rect.bottom - rect.top,
        nullptr,
        nullptr,
        hInstance,
        nullptr
    );

    if (!hwnd)
    {
        FreeLibrary(g_richEditModule);
        return 1;
    }

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg{};

    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    FreeLibrary(g_richEditModule);

    return static_cast<int>(msg.wParam);
}
