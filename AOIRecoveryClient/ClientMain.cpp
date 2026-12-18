#define WIN32_LEAN_AND_MEAN
#define _RICHEDIT_VER 0x0500

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <richedit.h>

#include <string>
#include <thread>
#include <atomic>
#include <mutex>
#include <vector>

#include "../Common/Config.h"
#include "../Common/Network.h"
#include "../Common/Logger.h"
#include "AoiReset.h"
#include "F4XAutomation.h"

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

// ============================================================
// GLOBAL WORKER STATE
// ============================================================

std::atomic<bool> g_clientRunning(false);
std::atomic<bool> g_workerActive(false);

std::atomic<SOCKET> g_activeSocket(INVALID_SOCKET);

std::thread g_workerThread;

// Server response state
static std::atomic<bool> g_responseReceived(false);
static std::atomic<bool> g_receiverFinished(false);

static std::mutex g_responseMutex;
static std::string g_serverResponse;

// ============================================================
// COLOR - SAME AS SERVER UI
// ============================================================

const COLORREF UI_COLOR_BACKGROUND = RGB(25, 28, 34);
const COLORREF UI_COLOR_PANEL = RGB(34, 38, 45);
const COLORREF UI_COLOR_TEXT = RGB(230, 233, 238);
const COLORREF UI_COLOR_MUTED = RGB(145, 153, 165);
const COLORREF UI_COLOR_GREEN = RGB(70, 210, 130);
const COLORREF UI_COLOR_RED = RGB(235, 85, 85);
const COLORREF UI_COLOR_BLUE = RGB(75, 145, 235);

// ============================================================
// STRING CONVERSION
// ============================================================

std::wstring Utf8ToWide(const std::string& text)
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

    if (size <= 0)
        return L"";

    std::vector<wchar_t> buffer(size);

    MultiByteToWideChar(
        CP_UTF8,
        0,
        text.c_str(),
        -1,
        buffer.data(),
        size
    );

    return std::wstring(buffer.data());
}

std::string WideToUtf8(const std::wstring& text)
{
    if (text.empty())
        return "";

    int size = WideCharToMultiByte(
        CP_UTF8,
        0,
        text.c_str(),
        -1,
        nullptr,
        0,
        nullptr,
        nullptr
    );

    if (size <= 0)
        return "";

    std::vector<char> buffer(size);

    WideCharToMultiByte(
        CP_UTF8,
        0,
        text.c_str(),
        -1,
        buffer.data(),
        size,
        nullptr,
        nullptr
    );

    return std::string(buffer.data());
}

// ============================================================
// UI LOGGING
// ============================================================

void AppendLogToUI(const std::string& message)
{
    if (!g_mainWindow || !IsWindow(g_mainWindow))
        return;

    std::wstring* logText = new std::wstring(
        Utf8ToWide(message) + L"\r\n"
    );

    if (!PostMessageW(
        g_mainWindow,
        WM_APP_LOG,
        0,
        reinterpret_cast<LPARAM>(logText)
    ))
    {
        delete logText;
    }
}

void AppendLogText(const std::wstring& message)
{
    if (!g_logEdit)
        return;

    SendMessageW(
        g_logEdit,
        EM_SETSEL,
        static_cast<WPARAM>(-1),
        static_cast<LPARAM>(-1)
    );

    SendMessageW(
        g_logEdit,
        EM_REPLACESEL,
        FALSE,
        reinterpret_cast<LPARAM>(message.c_str())
    );

    SendMessageW(
        g_logEdit,
        EM_SCROLLCARET,
        0,
        0
    );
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

    sockaddr_in serverAddress = {};

    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons(AOIConfig::SERVER_PORT);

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
            std::lock_guard<std::mutex> lock(g_responseMutex);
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

    if (AOIReset::ClickReset(false))
    {
        AOILogger::Info(
            "Additional popup detected. RESET clicked."
        );

        Sleep(AOIConfig::POPUP_CLICK_COOLDOWN_MS);

        return true;
    }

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
        GetTickCount64() - startTime < waitTime
        )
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
    {
        receiverThread.join();
    }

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
    WSADATA wsaData = {};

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
            0,
            0
        );

        return;
    }

    AOILogger::Info("AOI Recovery Client started.");
    AOILogger::Info("Monitoring AOI popups...");

    // ========================================================
    // RECOVERY STATE
    // ========================================================

    bool recoveryCycleActive = false;
    bool launchWaitCompleted = false;
    bool startPending = false;

    SOCKET serverSocket = INVALID_SOCKET;
    std::thread receiverThread;

    // ========================================================
    // MAIN MONITORING LOOP
    // ========================================================

    while (g_clientRunning)
    {
        // ====================================================
        // STATE 1: NORMAL MONITORING
        // ====================================================

        if (!recoveryCycleActive)
        {
            if (AOIReset::ClickReset(true))
            {
                if (!g_clientRunning)
                    break;

                AOILogger::Info(
                    "Allowed error detected."
                );

                AOILogger::Info(
                    "First popup RESET clicked."
                );

                recoveryCycleActive = true;

                Sleep(AOIConfig::POPUP_CLICK_COOLDOWN_MS);

                if (!g_clientRunning)
                    break;

                // --------------------------------------------
                // CONNECT TO SERVER
                // --------------------------------------------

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

                // --------------------------------------------
                // SEND RECOVER
                // --------------------------------------------

                if (!AOINetwork::SendLine(
                    serverSocket,
                    "RECOVER"
                ))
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

                // --------------------------------------------
                // RESET RESPONSE STATE
                // --------------------------------------------

                g_responseReceived = false;
                g_receiverFinished = false;

                {
                    std::lock_guard<std::mutex> lock(g_responseMutex);
                    g_serverResponse.clear();
                }

                // --------------------------------------------
                // START RECEIVER THREAD
                // --------------------------------------------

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

            // -----------------------------------------------
            // MONITOR ADDITIONAL POPUPS
            // -----------------------------------------------

            if (!g_responseReceived && !g_receiverFinished)
            {
                additionalPopupHandled =
                    MonitorAdditionalPopups();
            }

            if (!g_clientRunning)
                break;

            // =================================================
            // STATE 2.1: SERVER RESPONSE RECEIVED
            // =================================================

            if (g_responseReceived && !launchWaitCompleted)
            {
                std::string response;

                {
                    std::lock_guard<std::mutex> lock(g_responseMutex);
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

                    AOILogger::Info(
                        "Recovery cycle reset. "
                        "Monitoring for the next allowed error."
                    );
                }
                else
                {
                    AOILogger::Error(
                        "Unexpected Server response: " + response
                    );

                    startPending = false;
                    recoveryCycleActive = false;
                    launchWaitCompleted = false;

                    AOILogger::Info(
                        "Recovery cycle reset. "
                        "Monitoring for the next allowed error."
                    );
                }
            }

            // =================================================
            // STATE 2.2: SERVER DISCONNECTED
            // =================================================

            else if (
                !g_responseReceived &&
                g_receiverFinished &&
                !launchWaitCompleted
                )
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
                    "Recovery cycle reset. "
                    "Monitoring for the next allowed error."
                );
            }

            // =================================================
            // STATE 3: WAITING FOR F4X START
            // =================================================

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
                    AOILogger::Info(
                        "Popup handled. START postponed."
                    );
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
        0,
        0
    );
}

// ============================================================
// START CLIENT
// ============================================================

void StartClient()
{
    if (g_workerActive)
        return;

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
        SetWindowTextW(g_ipEdit, ipWide.c_str());
    }

    std::string serverIP = WideToUtf8(ipWide);

    g_responseReceived = false;
    g_receiverFinished = false;

    {
        std::lock_guard<std::mutex> lock(g_responseMutex);
        g_serverResponse.clear();
    }

    g_clientRunning = true;
    g_workerActive = true;

    EnableWindow(g_ipEdit, FALSE);

    InvalidateRect(g_mainWindow, nullptr, TRUE);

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

    InvalidateRect(g_mainWindow, nullptr, TRUE);
}

// ============================================================
// DRAW UI
// ============================================================

void DrawClientUI(HDC hdc)
{
    RECT clientRect{
        0, 0,
        CLIENT_WIDTH,
        CLIENT_HEIGHT
    };

    HBRUSH background = CreateSolidBrush(UI_COLOR_BACKGROUND);
    FillRect(hdc, &clientRect, background);
    DeleteObject(background);

    SetBkMode(hdc, TRANSPARENT);

    // --------------------------------------------------------
    // HEADER
    // --------------------------------------------------------

    HFONT oldFont = (HFONT)SelectObject(hdc, g_fontTitle);
    SetTextColor(hdc, UI_COLOR_TEXT);

    TextOutW(hdc, 12, 12, L"AOI CLIENT", 10);

    SelectObject(hdc, oldFont);

    // Client badge
    RECT badgeRect{ 365, 12, 468, 30 };

    HBRUSH badgeBrush = CreateSolidBrush(UI_COLOR_PANEL);
    FillRect(hdc, &badgeRect, badgeBrush);
    DeleteObject(badgeBrush);

    oldFont = (HFONT)SelectObject(hdc, g_fontSmall);
    SetTextColor(hdc, UI_COLOR_GREEN);

    DrawTextW(
        hdc,
        L"CLIENT",
        -1,
        &badgeRect,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE
    );

    SelectObject(hdc, oldFont);

    // Header separator
    HPEN separatorPen = CreatePen(
        PS_SOLID,
        1,
        RGB(58, 64, 74)
    );

    HPEN oldPen = (HPEN)SelectObject(hdc, separatorPen);

    MoveToEx(hdc, 12, 44, nullptr);
    LineTo(hdc, 468, 44);

    // --------------------------------------------------------
    // STATUS
    // --------------------------------------------------------

    oldFont = (HFONT)SelectObject(hdc, g_fontNormal);
    SetTextColor(hdc, UI_COLOR_TEXT);

    TextOutW(hdc, 20, 62, L"Client Status", 13);

    bool running = g_clientRunning.load();
    bool stopping = g_workerActive.load() && !running;

    if (stopping)
    {
        SetTextColor(hdc, UI_COLOR_MUTED);
        TextOutW(hdc, 370, 62, L"STOPPING", 8);
    }
    else
    {
        SetTextColor(
            hdc,
            running ? UI_COLOR_GREEN : UI_COLOR_RED
        );

        TextOutW(
            hdc,
            390,
            62,
            running ? L"ON" : L"OFF",
            running ? 2 : 3
        );
    }

    // Status indicator
    HBRUSH statusBrush = CreateSolidBrush(
        stopping
        ? UI_COLOR_MUTED
        : (running ? UI_COLOR_GREEN : UI_COLOR_RED)
    );

    HBRUSH previousBrush = (HBRUSH)SelectObject(
        hdc,
        statusBrush
    );

    Ellipse(hdc, 425, 68, 437, 80);

    SelectObject(hdc, previousBrush);
    DeleteObject(statusBrush);

    SelectObject(hdc, oldFont);

    // --------------------------------------------------------
    // SERVER IP LABEL
    // --------------------------------------------------------

    oldFont = (HFONT)SelectObject(hdc, g_fontNormal);
    SetTextColor(hdc, UI_COLOR_MUTED);

    TextOutW(hdc, 20, 98, L"Server IP:", 10);

    SelectObject(hdc, oldFont);

    // --------------------------------------------------------
    // SWITCH
    // --------------------------------------------------------

    RECT switchRect{ 420, 94, 468, 116 };

    HBRUSH switchBrush = CreateSolidBrush(
        running
        ? RGB(35, 120, 85)
        : RGB(75, 80, 90)
    );

    previousBrush = (HBRUSH)SelectObject(
        hdc,
        switchBrush
    );

    HPEN switchPen = CreatePen(
        PS_SOLID,
        1,
        running
        ? RGB(35, 120, 85)
        : RGB(75, 80, 90)
    );

    HPEN previousPen = (HPEN)SelectObject(
        hdc,
        switchPen
    );

    RoundRect(
        hdc,
        switchRect.left,
        switchRect.top,
        switchRect.right,
        switchRect.bottom,
        22,
        22
    );

    SelectObject(hdc, previousBrush);
    SelectObject(hdc, previousPen);

    DeleteObject(switchBrush);
    DeleteObject(switchPen);

    // Switch knob
    HBRUSH knobBrush = CreateSolidBrush(RGB(245, 245, 245));

    previousBrush = (HBRUSH)SelectObject(
        hdc,
        knobBrush
    );

    int knobX = running ? 444 : 423;

    Ellipse(
        hdc,
        knobX,
        96,
        knobX + 18,
        114
    );

    SelectObject(hdc, previousBrush);
    DeleteObject(knobBrush);

    // --------------------------------------------------------
    // LOG HEADER
    // --------------------------------------------------------

    SelectObject(hdc, separatorPen);

    MoveToEx(hdc, 12, 132, nullptr);
    LineTo(hdc, 468, 132);

    oldFont = (HFONT)SelectObject(hdc, g_fontNormal);
    SetTextColor(hdc, UI_COLOR_TEXT);

    TextOutW(hdc, 12, 143, L"LOG", 3);

    SelectObject(hdc, oldFont);

    // --------------------------------------------------------
    // FOOTER
    // --------------------------------------------------------

    oldFont = (HFONT)SelectObject(hdc, g_fontSmall);
    SetTextColor(hdc, UI_COLOR_MUTED);

    const wchar_t* footerText = L"AOI Auto Recovery Client";

    SIZE footerSize{};

    GetTextExtentPoint32W(
        hdc,
        footerText,
        static_cast<int>(wcslen(footerText)),
        &footerSize
    );

    int footerX = (CLIENT_WIDTH - footerSize.cx) / 2;

    TextOutW(
        hdc,
        footerX,
        317,
        footerText,
        static_cast<int>(wcslen(footerText))
    );

    SelectObject(hdc, oldFont);

    SelectObject(hdc, oldPen);
    DeleteObject(separatorPen);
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
        g_fontNormal = CreateFontW(
            -16, 0, 0, 0,
            FW_NORMAL,
            FALSE, FALSE, FALSE,
            DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY,
            DEFAULT_PITCH,
            L"Segoe UI"
        );

        g_fontTitle = CreateFontW(
            -23, 0, 0, 0,
            FW_BOLD,
            FALSE, FALSE, FALSE,
            DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY,
            DEFAULT_PITCH,
            L"Segoe UI"
        );

        g_fontSmall = CreateFontW(
            -12, 0, 0, 0,
            FW_NORMAL,
            FALSE, FALSE, FALSE,
            DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY,
            DEFAULT_PITCH,
            L"Segoe UI"
        );

        g_backgroundBrush = CreateSolidBrush(UI_COLOR_BACKGROUND);
        g_editBrush = CreateSolidBrush(UI_COLOR_PANEL);

        // ----------------------------------------------------
        // SERVER IP INPUT
        // ----------------------------------------------------

        g_ipEdit = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"EDIT",
            L"1.1.1.1",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            95,
            94,
            260,
            24,
            hwnd,
            (HMENU)IDC_IP_EDIT,
            GetModuleHandleW(nullptr),
            nullptr
        );

        SendMessageW(
            g_ipEdit,
            WM_SETFONT,
            (WPARAM)g_fontNormal,
            TRUE
        );

        // ----------------------------------------------------
        // LOG WINDOW
        // ----------------------------------------------------

        g_richEditModule = LoadLibraryW(L"Msftedit.dll");

        g_logEdit = CreateWindowExW(
            WS_EX_CLIENTEDGE,
            L"RICHEDIT50W",
            L"",
            WS_CHILD | WS_VISIBLE |
            ES_MULTILINE |
            ES_READONLY |
            WS_VSCROLL |
            ES_AUTOVSCROLL,
            12,
            166,
            456,
            145,
            hwnd,
            (HMENU)IDC_LOG_EDIT,
            GetModuleHandleW(nullptr),
            nullptr
        );

        SendMessageW(
            g_logEdit,
            WM_SETFONT,
            (WPARAM)g_fontSmall,
            TRUE
        );

        SendMessageW(
            g_logEdit,
            EM_SETBKGNDCOLOR,
            0,
            UI_COLOR_PANEL
        );

        CHARFORMAT2W logFormat = {};

        logFormat.cbSize = sizeof(logFormat);
        logFormat.dwMask = CFM_COLOR | CFM_FACE | CFM_SIZE;
        logFormat.crTextColor = UI_COLOR_TEXT;
        logFormat.yHeight = 150;

        wcscpy_s(
            logFormat.szFaceName,
            LF_FACESIZE,
            L"Consolas"
        );

        SendMessageW(
            g_logEdit,
            EM_SETCHARFORMAT,
            SCF_ALL,
            (LPARAM)&logFormat
        );

        // Register logger callback
        AOILogger::SetCallback(AppendLogToUI);

        AppendLogText(L"[INFO] AOI Recovery Client initialized.\r\n");

        return 0;
    }

    case WM_CTLCOLOREDIT:
    {
        HDC hdc = (HDC)wParam;

        SetTextColor(hdc, UI_COLOR_TEXT);
        SetBkColor(hdc, UI_COLOR_PANEL);

        return (LRESULT)g_editBrush;
    }

    case WM_PAINT:
    {
        PAINTSTRUCT ps{};

        HDC hdc = BeginPaint(hwnd, &ps);

        HDC memoryDC = CreateCompatibleDC(hdc);

        HBITMAP bitmap = CreateCompatibleBitmap(
            hdc,
            CLIENT_WIDTH,
            CLIENT_HEIGHT
        );

        HBITMAP oldBitmap = (HBITMAP)SelectObject(
            memoryDC,
            bitmap
        );

        DrawClientUI(memoryDC);

        BitBlt(
            hdc,
            0,
            0,
            CLIENT_WIDTH,
            CLIENT_HEIGHT,
            memoryDC,
            0,
            0,
            SRCCOPY
        );

        SelectObject(memoryDC, oldBitmap);

        DeleteObject(bitmap);
        DeleteDC(memoryDC);

        EndPaint(hwnd, &ps);

        return 0;
    }

    case WM_LBUTTONUP:
    {
        int x = LOWORD(lParam);
        int y = HIWORD(lParam);

        if (x >= 416 && x <= 472 &&
            y >= 88 && y <= 122)
        {
            if (!g_workerActive)
            {
                StartClient();
            }
            else if (g_clientRunning)
            {
                StopClient();
            }
        }

        return 0;
    }

    case WM_APP_LOG:
    {
        std::wstring* logText =
            reinterpret_cast<std::wstring*>(lParam);

        if (logText)
        {
            AppendLogText(*logText);
            delete logText;
        }

        return 0;
    }

    case WM_APP_WORKER_STOPPED:
    {
        if (g_workerThread.joinable())
            g_workerThread.join();

        EnableWindow(g_ipEdit, TRUE);

        InvalidateRect(hwnd, nullptr, TRUE);

        return 0;
    }

    case WM_DESTROY:
    {
        StopClient();

        if (g_workerThread.joinable())
            g_workerThread.join();

        AOILogger::SetCallback({});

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

        if (g_richEditModule)
            FreeLibrary(g_richEditModule);

        PostQuitMessage(0);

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

// ============================================================
// WINDOWS ENTRY POINT
// ============================================================

int WINAPI wWinMain(
    HINSTANCE hInstance,
    HINSTANCE,
    PWSTR,
    int nCmdShow)
{
    const wchar_t CLASS_NAME[] = L"AOIRecoveryClientWindow";

    WNDCLASSW wc = {};

    wc.lpfnWndProc = WindowProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = CLASS_NAME;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;

    RegisterClassW(&wc);

    RECT windowRect{
        0,
        0,
        CLIENT_WIDTH,
        CLIENT_HEIGHT
    };

    AdjustWindowRect(
        &windowRect,
        WS_OVERLAPPED |
        WS_CAPTION |
        WS_SYSMENU |
        WS_MINIMIZEBOX,
        FALSE
    );

    g_mainWindow = CreateWindowExW(
        0,
        CLASS_NAME,
        L"AOI Auto Recovery Client",
        WS_OVERLAPPED |
        WS_CAPTION |
        WS_SYSMENU |
        WS_MINIMIZEBOX,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        windowRect.right - windowRect.left,
        windowRect.bottom - windowRect.top,
        nullptr,
        nullptr,
        hInstance,
        nullptr
    );

    if (!g_mainWindow)
        return 0;

    ShowWindow(g_mainWindow, nCmdShow);
    UpdateWindow(g_mainWindow);

    MSG msg{};

    while (GetMessageW(&msg, nullptr, 0, 0))
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    return static_cast<int>(msg.wParam);
}
