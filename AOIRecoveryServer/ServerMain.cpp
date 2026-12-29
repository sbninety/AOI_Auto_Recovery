#define WIN32_LEAN_AND_MEAN
#define _RICHEDIT_VER 0x0500

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <richedit.h>
#include "resource.h"

#include <string>
#include <thread>
#include <chrono>
#include <atomic>
#include <sstream>
#include <iomanip>
#include <mutex>

#include "../Common/Config.h"
#include "../Common/Network.h"
#include "../Common/Logger.h"
#include "LauncherAutomation.h"
#include <commctrl.h>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "Ws2_32.lib")

// ============================================================
// UI CONFIGURATION
// ============================================================

constexpr int CLIENT_WIDTH = 480;
constexpr int CLIENT_HEIGHT = 336;

constexpr int IDC_LOG_EDIT = 1003;

constexpr UINT WM_APP_LOG = WM_APP + 1;
constexpr UINT WM_APP_SERVER_STOPPED = WM_APP + 2;
constexpr UINT WM_APP_IP_UPDATED = WM_APP + 3;

// Colors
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

// ============================================================
// GLOBAL VARIABLES
// ============================================================

HWND g_mainWindow = nullptr;
HWND g_logEdit = nullptr;

HFONT g_fontNormal = nullptr;
HFONT g_fontTitle = nullptr;
HFONT g_fontSmall = nullptr;

HBRUSH g_backgroundBrush = nullptr;

std::atomic<bool> g_serverRunning(false);
std::atomic<bool> g_workerActive(false);
std::atomic<bool> g_recoveryRunning(false);

std::atomic<bool> g_closeRequested(false);

std::thread g_serverThread;

HMODULE g_richEditModule = nullptr;

float g_switchProgress = 0.0f;
float g_switchTarget = 0.0f;

constexpr UINT_PTR SWITCH_TIMER_ID = 1;
constexpr UINT SWITCH_TIMER_INTERVAL = 16;

std::mutex g_ipMutex;
std::wstring g_serverIP;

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
// LOG CONVERSION
// ============================================================

std::wstring ToWide(const std::string& text)
{
    if (text.empty())
        return L"";

    int size = MultiByteToWideChar(
        CP_UTF8,
        0,
        text.c_str(),
        -1,
        nullptr,
        0
    );

    UINT codePage = CP_UTF8;

    if (size <= 0)
    {
        codePage = CP_ACP;

        size = MultiByteToWideChar(
            codePage,
            0,
            text.c_str(),
            -1,
            nullptr,
            0
        );
    }

    if (size <= 0)
        return L"";

    std::wstring result(size, L'\0');

    MultiByteToWideChar(
        codePage,
        0,
        text.c_str(),
        -1,
        &result[0],
        size
    );

    result.resize(size - 1);

    return result;
}

// ============================================================
// GET SERVER LAN IP
// ============================================================

std::wstring GetServerLocalIP()
{
    char hostname[256] = {};

    if (gethostname(hostname, sizeof(hostname)) == SOCKET_ERROR)
        return L"Unavailable";

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    addrinfo* result = nullptr;

    if (getaddrinfo(hostname, nullptr, &hints, &result) != 0)
        return L"Unavailable";

    std::wstring selectedIP;

    for (addrinfo* ptr = result; ptr != nullptr; ptr = ptr->ai_next)
    {
        sockaddr_in* address =
            reinterpret_cast<sockaddr_in*>(ptr->ai_addr);

        unsigned long ip = ntohl(address->sin_addr.s_addr);

        unsigned int first = (ip >> 24) & 0xFF;
        unsigned int second = (ip >> 16) & 0xFF;

        // Bỏ loopback
        if (first == 127)
            continue;

        // Bỏ APIPA
        if (first == 169 && second == 254)
            continue;

        wchar_t buffer[INET_ADDRSTRLEN] = {};

        if (InetNtopW(
            AF_INET,
            &address->sin_addr,
            buffer,
            INET_ADDRSTRLEN))
        {
            selectedIP = buffer;
            break;
        }
    }

    freeaddrinfo(result);

    return selectedIP.empty() ? L"Unavailable" : selectedIP;
}

// ============================================================
// LOG SYSTEM
// ============================================================

void ServerLog(const std::string& message)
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
        << ToWide(message)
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
// APPEND COLORED TEXT TO RICH EDIT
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
    format.dwMask = CFM_COLOR | CFM_FACE | CFM_SIZE;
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
        0,
        0
    );
}

COLORREF GetLogMessageColor(const std::wstring& message)
{
    if (message.find(L"[ERROR]") != std::wstring::npos ||
        message.find(L"failed") != std::wstring::npos ||
        message.find(L"Failed") != std::wstring::npos)
    {
        return COLOR_RED;
    }

    if (message.find(L"[WARNING]") != std::wstring::npos)
        return COLOR_YELLOW;

    if (message.find(L"Client connected") != std::wstring::npos ||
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

    std::wstring timestamp = text.substr(0, separator);
    std::wstring message = text.substr(separator + 1);

    // Remove trailing newlines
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
// UI DRAWING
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
        hdc,
        x,
        y,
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
        left,
        top,
        right,
        bottom,
        radius,
        radius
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
    if (progress < 0.0f) progress = 0.0f;
    if (progress > 1.0f) progress = 1.0f;

    int r1 = GetRValue(from);
    int g1 = GetGValue(from);
    int b1 = GetBValue(from);

    int r2 = GetRValue(to);
    int g2 = GetGValue(to);
    int b2 = GetBValue(to);

    int r = static_cast<int>(r1 + (r2 - r1) * progress);
    int g = static_cast<int>(g1 + (g2 - g1) * progress);
    int b = static_cast<int>(b1 + (b2 - b1) * progress);

    return RGB(r, g, b);
}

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

void DrawServerUI(HDC hdc)
{
    RECT rect{ 0, 0, CLIENT_WIDTH, CLIENT_HEIGHT };
    FillRect(hdc, &rect, g_backgroundBrush);

    bool running = g_serverRunning.load();
    bool stopping = !running && g_workerActive.load();

    // --------------------------------------------------------
    // HEADER
    // --------------------------------------------------------

    DrawText(
        hdc,
        L"AOI SERVER",
        12, 14,
        g_fontTitle,
        COLOR_TEXT
    );

    // Header status badge
    DrawRoundedRect(
        hdc,
        365, 12,
        468, 30,
        12,
        running ? COLOR_GREEN_LIGHT : RGB(243, 244, 246)
    );

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(
        hdc,
        running ? COLOR_GREEN : COLOR_MUTED
    );

    HFONT oldBadgeFont = static_cast<HFONT>(
        SelectObject(hdc, g_fontSmall)
        );

    RECT badgeTextRect{ 365, 12, 468, 30 };

    DrawTextW(
        hdc,
        running ? L"SERVER ON" : L"SERVER OFF",
        -1,
        &badgeTextRect,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE
    );

    SelectObject(hdc, oldBadgeFont);

    // Header separator
    HPEN separatorPen = CreatePen(
        PS_SOLID, 1, RGB(229, 231, 235)
    );

    HPEN oldPen = static_cast<HPEN>(
        SelectObject(hdc, separatorPen)
        );

    MoveToEx(hdc, 12, 44, nullptr);
    LineTo(hdc, 468, 44);

    SelectObject(hdc, oldPen);
    DeleteObject(separatorPen);

    // --------------------------------------------------------
    // SERVER STATUS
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

    // Status indicator
    DrawCircle(
        hdc,
        425, 72,
        4,
        statusColor
    );

    // Status text
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, statusColor);

    HFONT oldFontStatus = static_cast<HFONT>(
        SelectObject(hdc, g_fontNormal)
        );

    RECT statusRect{ 435, 60, 468, 84 };

    DrawTextW(
        hdc,
        running ? L"ON" :
        stopping ? L"..." : L"OFF",
        -1,
        &statusRect,
        DT_RIGHT | DT_VCENTER | DT_SINGLELINE
    );

    SelectObject(hdc, oldFontStatus);

    // --------------------------------------------------------
    // ANIMATED TOGGLE SWITCH
    // --------------------------------------------------------

    if (running)
    {
        std::wstring ip;

        {
            std::lock_guard<std::mutex> lock(g_ipMutex);
            ip = g_serverIP;
        }

        std::wstring ipText = L"IP: " + ip;

        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, COLOR_GREEN);

        HFONT oldIPFont = static_cast<HFONT>(
            SelectObject(hdc, g_fontNormal)
            );

        TextOutW(
            hdc,
            20,
            98,
            ipText.c_str(),
            static_cast<int>(ipText.length())
        );

        SelectObject(hdc, oldIPFont);
    }

    // Animated toggle switch
    COLORREF switchColor = BlendColor(
        RGB(209, 213, 219),
        COLOR_GREEN,
        g_switchProgress
    );

    // Switch track
    DrawRoundedRect(
        hdc,
        420, 94,
        468, 116,
        22,
        switchColor
    );

    // Switch knob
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

    separatorPen = CreatePen(
        PS_SOLID, 1, RGB(229, 231, 235)
    );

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
    // ROUNDED LOG BACKGROUND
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

    HFONT oldFooterFont = (HFONT)SelectObject(hdc, g_fontSmall);

    const wchar_t* footerText = L"Copyright by Sbtxh";
    SIZE footerSize{};

    GetTextExtentPoint32W(
        hdc, footerText,
        static_cast<int>(wcslen(footerText)),
        &footerSize
    );

    int footerX = (CLIENT_WIDTH - footerSize.cx) / 2;

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(150, 150, 150));

    TextOutW(hdc, footerX, 317, footerText,
        static_cast<int>(wcslen(footerText)));

    SelectObject(hdc, oldFooterFont);
}

// ============================================================
// WAIT
// ============================================================

void WaitSeconds(int seconds)
{
    std::this_thread::sleep_for(
        std::chrono::seconds(seconds)
    );
}

// ============================================================
// SEND FAILURE
// ============================================================

bool SendFailure(
    SOCKET clientSocket,
    const std::string& reason)
{
    ServerLog("[ERROR] " + reason);

    AOINetwork::SendLine(
        clientSocket,
        "RECOVERY_FAILED"
    );

    return false;
}

// ============================================================
// AOI REAL RECOVERY
// ============================================================

bool ExecuteRealRecovery()
{
    ServerLog("[INFO] Searching AOI Software Launcher...");

    HWND launcher = AOILauncher::FindWindowByTitle(
        L"AOI Software Launcher"
    );

    if (!launcher)
    {
        ServerLog(
            "[ERROR] AOI Launcher window not found."
        );

        return false;
    }

    ServerLog("[INFO] AOI Launcher found.");

    // STEP 1: Close All

    ServerLog("[INFO] Bringing AOI Launcher to foreground...");

    if (!AOILauncher::ClickCloseAll(launcher))
    {
        ServerLog("[ERROR] Failed to click Close All.");
        return false;
    }

    ServerLog("[INFO] Close All click sent.");

    // STEP 2: Wait confirmation

    ServerLog("[INFO] Waiting for confirmation popup...");

    HWND popup = nullptr;

    if (!AOILauncher::WaitForPopup(
        launcher,
        popup,
        AOIConfig::POPUP_WAIT_SECONDS))
    {
        ServerLog("[ERROR] Confirmation popup not found.");
        return false;
    }

    ServerLog("[INFO] Confirmation popup detected.");

    // STEP 3: Click Yes

    if (!AOILauncher::ClickYes(popup))
    {
        ServerLog("[ERROR] Failed to click Yes.");
        return false;
    }

    ServerLog("[INFO] Yes click sent.");

    // STEP 4: Wait popup closed

    ServerLog("[INFO] Waiting for confirmation popup to close...");

    if (!AOILauncher::WaitForPopupClosed(
        popup,
        AOIConfig::POPUP_WAIT_SECONDS))
    {
        ServerLog("[ERROR] Confirmation popup did not close.");
        return false;
    }

    // STEP 5: Wait after Close All

    ServerLog(
        "[INFO] Waiting after Close All confirmation..."
    );

    WaitSeconds(AOIConfig::CLOSE_ALL_WAIT_SECONDS);

    // STEP 6: Find Launcher again

    launcher = AOILauncher::FindWindowByTitle(
        L"AOI Software Launcher"
    );

    if (!launcher)
    {
        ServerLog(
            "[ERROR] AOI Launcher disappeared before Launch."
        );

        return false;
    }

    // STEP 7: Launch

    if (!AOILauncher::ClickLaunch(launcher))
    {
        ServerLog("[ERROR] Failed to click Launch.");
        return false;
    }

    ServerLog("[INFO] Launch click sent.");

    return true;
}

// ============================================================
// HANDLE CLIENT
// ============================================================

void HandleClient(SOCKET clientSocket)
{
    std::string command;

    if (!AOINetwork::ReceiveLine(
        clientSocket,
        command))
    {
        ServerLog("[ERROR] Failed to receive command.");

        closesocket(clientSocket);
        return;
    }

    ServerLog("[INFO] Received command: " + command);

    if (command != "RECOVER")
    {
        ServerLog("[WARNING] Invalid command received.");

        AOINetwork::SendLine(
            clientSocket,
            "INVALID_COMMAND"
        );

        closesocket(clientSocket);
        return;
    }

    bool expected = false;

    if (!g_recoveryRunning.compare_exchange_strong(
        expected,
        true))
    {
        ServerLog("[WARNING] Recovery already running.");

        AOINetwork::SendLine(
            clientSocket,
            "RECOVERY_BUSY"
        );

        closesocket(clientSocket);
        return;
    }

    struct RecoveryGuard
    {
        ~RecoveryGuard()
        {
            g_recoveryRunning.store(false);
        }
    } guard;

    ServerLog("[INFO] Mode: REAL MOUSE CLICK");

    bool success = ExecuteRealRecovery();

    if (!success)
    {
        SendFailure(
            clientSocket,
            "Recovery failed. Client was not notified to Start."
        );

        closesocket(clientSocket);
        return;
    }

    if (AOINetwork::SendLine(
        clientSocket,
        "LAUNCH_OK"))
    {
        ServerLog(
            "[INFO] Launch completed. Client notified."
        );
    }
    else
    {
        ServerLog(
            "[ERROR] Failed to notify client."
        );
    }

    closesocket(clientSocket);
}

// ============================================================
// SERVER WORKER
// ============================================================

void ServerWorkerFinished()
{
    std::lock_guard<std::mutex> lock(g_ipMutex);
    g_serverIP.clear();

    g_serverRunning.store(false);
    g_workerActive.store(false);

    ServerLog("[INFO] Server stopped.");

    HWND window = g_mainWindow;

    if (window && IsWindow(window))
    {
        PostMessageW(
            window,
            WM_APP_SERVER_STOPPED,
            0,
            0
        );
    }
}

void ServerWorker()
{
    WSADATA wsaData{};

    if (WSAStartup(
        MAKEWORD(2, 2),
        &wsaData) != 0)
    {
        ServerLog("[ERROR] WSAStartup failed.");
        ServerWorkerFinished();
        return;
    }

    SOCKET serverSocket = socket(
        AF_INET,
        SOCK_STREAM,
        IPPROTO_TCP
    );

    if (serverSocket == INVALID_SOCKET)
    {
        ServerLog("[ERROR] Cannot create socket.");

        WSACleanup();
        ServerWorkerFinished();
        return;
    }

    sockaddr_in serverAddress{};

    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port =
        htons(AOIConfig::SERVER_PORT);

    serverAddress.sin_addr.s_addr = INADDR_ANY;

    if (bind(
        serverSocket,
        reinterpret_cast<sockaddr*>(&serverAddress),
        sizeof(serverAddress)) == SOCKET_ERROR)
    {
        ServerLog("[ERROR] Bind failed.");

        closesocket(serverSocket);
        WSACleanup();
        ServerWorkerFinished();
        return;
    }

    if (listen(
        serverSocket,
        SOMAXCONN) == SOCKET_ERROR)
    {
        ServerLog("[ERROR] Listen failed.");

        closesocket(serverSocket);
        WSACleanup();
        ServerWorkerFinished();
        return;
    }

    // Get LAN IP
    std::wstring localIP = GetServerLocalIP();

    {
        std::lock_guard<std::mutex> lock(g_ipMutex);
        g_serverIP = localIP;
    }

    // Update UI
    if (g_mainWindow && IsWindow(g_mainWindow))
    {
        PostMessageW(
            g_mainWindow,
            WM_APP_IP_UPDATED,
            0,
            0
        );
    }

    ServerLog("[INFO] Server started.");

    {
        std::wstring ip;

        {
            std::lock_guard<std::mutex> lock(g_ipMutex);
            ip = g_serverIP;
        }

        ServerLog(
            "[INFO] Server IP: " +
            std::string(ip.begin(), ip.end())
        );
    }

    ServerLog("[INFO] Port: 8765");
    ServerLog("[INFO] Waiting for client connection...");

    // --------------------------------------------------------
    // ACCEPT LOOP
    // --------------------------------------------------------

    while (g_serverRunning.load())
    {
        fd_set readSet;

        FD_ZERO(&readSet);
        FD_SET(serverSocket, &readSet);

        timeval timeout{};

        timeout.tv_sec = 0;
        timeout.tv_usec = 500000;

        int result = select(
            0,
            &readSet,
            nullptr,
            nullptr,
            &timeout
        );

        if (!g_serverRunning.load())
            break;

        if (result == SOCKET_ERROR)
        {
            ServerLog("[ERROR] Select failed.");
            break;
        }

        if (result == 0)
            continue;

        SOCKET clientSocket = accept(
            serverSocket,
            nullptr,
            nullptr
        );

        if (clientSocket == INVALID_SOCKET)
        {
            if (g_serverRunning.load())
                ServerLog("[ERROR] Accept failed.");

            continue;
        }

        if (!g_serverRunning.load())
        {
            closesocket(clientSocket);
            break;
        }

        ServerLog("[INFO] Client connected.");

        // Prevent indefinite waiting for client command.
        DWORD timeoutMs = 3000;

        setsockopt(
            clientSocket,
            SOL_SOCKET,
            SO_RCVTIMEO,
            reinterpret_cast<const char*>(&timeoutMs),
            sizeof(timeoutMs)
        );

        HandleClient(clientSocket);

        if (g_serverRunning.load())
        {
            ServerLog(
                "[INFO] Waiting for client connection..."
            );
        }
    }

    closesocket(serverSocket);
    WSACleanup();

    ServerWorkerFinished();
}

// ============================================================
// START SERVER
// ============================================================

void StartServer()
{
    if (g_workerActive.load())
        return;

    if (g_serverThread.joinable())
        g_serverThread.join();

    g_serverRunning.store(true);
    g_workerActive.store(true);

    InvalidateRect(g_mainWindow, nullptr, FALSE);

    g_serverThread = std::thread(ServerWorker);
}

// ============================================================
// STOP SERVER
// ============================================================

void StopServer()
{
    if (!g_workerActive.load())
        return;

    ServerLog("[INFO] Stopping server...");

    g_serverRunning.store(false);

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

            g_backgroundBrush = CreateSolidBrush(
                UI_COLOR_BACKGROUND
            );

            // Rich Edit log area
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

            ServerLog("[INFO] AOI Recovery Server UI initialized.");
            ServerLog("[INFO] Server is currently OFF.");

            return 0;
        }

        // --------------------------------------------------------
        // PAINT
        // --------------------------------------------------------

        case WM_ERASEBKGND:
            return 1;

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

                    KillTimer(
                        hwnd,
                        SWITCH_TIMER_ID
                    );
                }
                else
                {
                    g_switchProgress += difference * 0.35f;
                }

                RECT switchRect{ 415, 88, 473, 123 };
                InvalidateRect(hwnd, &switchRect, FALSE);
            }

            return 0;
        }

        case WM_PAINT:
        {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);

            RECT clientRect{};
            GetClientRect(hwnd, &clientRect);

            int width = clientRect.right - clientRect.left;
            int height = clientRect.bottom - clientRect.top;

            HDC memoryDC = CreateCompatibleDC(hdc);

            HBITMAP memoryBitmap = CreateCompatibleBitmap(
                hdc,
                width,
                height
            );

            if (memoryDC && memoryBitmap)
            {
                HBITMAP oldBitmap = static_cast<HBITMAP>(
                    SelectObject(memoryDC, memoryBitmap)
                    );

                // Draw complete UI into memory first
                DrawServerUI(memoryDC);

                // Copy completed frame to screen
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
                DrawServerUI(hdc);
            }

            if (memoryBitmap)
                DeleteObject(memoryBitmap);

            if (memoryDC)
                DeleteDC(memoryDC);

            EndPaint(hwnd, &ps);

            return 0;
        }

        // --------------------------------------------------------
        // CLICK SWITCH
        // --------------------------------------------------------

        case WM_LBUTTONUP:
        {
            int x = LOWORD(lParam);
            int y = HIWORD(lParam);

            if (x >= 416 && x <= 472 &&
                y >= 88 && y <= 122)
            {
                if (g_serverRunning.load())
                {
                    StopServer();
                    AnimateSwitch(false);
                }
                else if (!g_workerActive.load())
                {
                    StartServer();
                    AnimateSwitch(true);
                }

                InvalidateRect(hwnd, nullptr, FALSE);
            }

            return 0;
        }

        // --------------------------------------------------------
        // LOG MESSAGE
        // --------------------------------------------------------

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

        // --------------------------------------------------------
        // SERVER STOPPED
        // --------------------------------------------------------

        case WM_APP_SERVER_STOPPED:
        {
            if (g_serverThread.joinable())
                g_serverThread.join();

            AnimateSwitch(false);

            InvalidateRect(hwnd, nullptr, TRUE);

            if (g_closeRequested.load())
            {
                DestroyWindow(hwnd);
            }

            return 0;
        }

        // --------------------------------------------------------
        // CLOSE WINDOW
        // --------------------------------------------------------

        case WM_CLOSE:
        {
            if (g_workerActive.load())
            {
                g_closeRequested.store(true);

                StopServer();

                return 0;
            }

            DestroyWindow(hwnd);

            return 0;
        }

        // --------------------------------------------------------
        // DESTROY
        // --------------------------------------------------------

        case WM_DESTROY:
        {
            if (g_serverThread.joinable())
                g_serverThread.join();

            g_mainWindow = nullptr;

            if (g_fontNormal)
                DeleteObject(g_fontNormal);

            if (g_fontTitle)
                DeleteObject(g_fontTitle);

            if (g_fontSmall)
                DeleteObject(g_fontSmall);

            if (g_backgroundBrush)
                DeleteObject(g_backgroundBrush);

            if (g_customScrollBar)
            {
                DestroyWindow(g_customScrollBar);
                g_customScrollBar = nullptr;
            }

            PostQuitMessage(0);

            return 0;
        }

        case WM_MOUSEWHEEL:
        {
            HandleLogMouseWheel(wParam);
            return 0;
        }

        case WM_APP_IP_UPDATED:
        {
            RECT ipRect{ 12, 88, 405, 125 };

            InvalidateRect(hwnd, &ipRect, FALSE);

            return 0;
        }

        case WM_COMMAND:
        {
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
    HINSTANCE instance,
    HINSTANCE,
    PWSTR,
    int nCmdShow)
{
    // Load Rich Edit library
    g_richEditModule = LoadLibraryW(L"Msftedit.dll");

    if (!g_richEditModule)
    {
        MessageBoxW(
            nullptr,
            L"Cannot load Msftedit.dll",
            L"AOI Recovery Server",
            MB_ICONERROR
        );

        return 1;
    }

    if (!RegisterCustomScrollBar(instance))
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
        L"AOIRecoveryServerWindow";

    WNDCLASSW wc{};

    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.lpszClassName = CLASS_NAME;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;

    wc.hIcon = LoadIconW(
        instance,
        MAKEINTRESOURCEW(101)
    );

    if (!RegisterClassW(&wc))
    {
        MessageBoxW(
            nullptr,
            L"Cannot register window class.",
            L"AOI Recovery Server",
            MB_ICONERROR
        );

        FreeLibrary(g_richEditModule);

        return 1;
    }

    // Fixed client size: 615 x 400
    RECT rect{
        0,
        0,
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
        L"AOI Server",
        windowStyle,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        rect.right - rect.left,
        rect.bottom - rect.top,
        nullptr,
        nullptr,
        instance,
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

    return 0;
}
