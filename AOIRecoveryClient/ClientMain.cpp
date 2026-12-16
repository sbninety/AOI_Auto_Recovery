#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <iostream>
#include <string>
#include <thread>
#include <atomic>
#include <mutex>

#include "../Common/Config.h"
#include "../Common/Network.h"
#include "../Common/Logger.h"
#include "AoiReset.h"
#include "F4XAutomation.h"

#pragma comment(lib, "Ws2_32.lib")

// ============================================================
// GLOBAL STATE
// ============================================================

// Server response state
static std::atomic<bool> g_responseReceived(false);
static std::atomic<bool> g_receiverFinished(false);

static std::mutex g_responseMutex;
static std::string g_serverResponse;

// ============================================================
// CONNECT TO SERVER
// ============================================================

SOCKET ConnectToServer(const char* serverIP)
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

    sockaddr_in serverAddress = {};

    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons(AOIConfig::SERVER_PORT);

    if (inet_pton(
        AF_INET,
        serverIP,
        &serverAddress.sin_addr
    ) != 1)
    {
        AOILogger::Error("Invalid Server IP address.");

        closesocket(sock);
        return INVALID_SOCKET;
    }

    AOILogger::Info(
        std::string("Connecting to Server: ") + serverIP
    );

    if (connect(
        sock,
        reinterpret_cast<sockaddr*>(&serverAddress),
        sizeof(serverAddress)
    ) == SOCKET_ERROR)
    {
        AOILogger::Error("Cannot connect to Server.");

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
        AOILogger::Error(
            "Server connection closed without response."
        );
    }

    g_receiverFinished = true;
}

// ============================================================
// ADDITIONAL POPUP MONITORING
// ============================================================

// Popup thứ hai trở đi:
// - Không OCR.
// - Không kiểm tra mã lỗi.
// - Chỉ tìm popup theo bộ lọc hình ảnh hiện tại.
// - Click RESET.

bool MonitorAdditionalPopups()
{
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

// Trong thời gian chờ Launcher:
// Client vẫn tiếp tục phát hiện và RESET popup mới.

void WaitForLauncherWhileMonitoring()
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

    while (GetTickCount64() - startTime < waitTime)
    {
        MonitorAdditionalPopups();

        Sleep(AOIConfig::CLIENT_MONITOR_INTERVAL_MS);
    }

    AOILogger::Info(
        "Launcher waiting period completed."
    );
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
        closesocket(sock);
        sock = INVALID_SOCKET;
    }
}

// ============================================================
// MAIN
// ============================================================

int main(int argc, char* argv[])
{
    std::cout
        << "========================================\n"
        << "          AOI AUTO RECOVERY CLIENT\n"
        << "========================================\n";

    // --------------------------------------------------------
    // Check arguments
    // --------------------------------------------------------

    if (argc < 2)
    {
        AOILogger::Error(
            "Missing Server IP address."
        );

        std::cout
            << "Usage: AOIRecoveryClient.exe 192.168.1.100\n";

        return 1;
    }

    const char* serverIP = argv[1];

    // --------------------------------------------------------
    // Initialize Winsock
    // --------------------------------------------------------

    WSADATA wsaData = {};

    if (WSAStartup(
        MAKEWORD(2, 2),
        &wsaData
    ) != 0)
    {
        AOILogger::Error("WSAStartup failed.");
        return 1;
    }

    // --------------------------------------------------------
    // Recovery state
    // --------------------------------------------------------

    bool recoveryCycleActive = false;
    bool launchWaitCompleted = false;
    bool startPending = false;

    SOCKET serverSocket = INVALID_SOCKET;
    std::thread receiverThread;

    AOILogger::Info("AOI Recovery Client started.");
    AOILogger::Info("Monitoring AOI popups...");

    // ========================================================
    // MAIN MONITORING LOOP
    // ========================================================

    while (true)
    {
        // ====================================================
        // STATE 1: NORMAL MONITORING
        // ====================================================

        if (!recoveryCycleActive)
        {
            // Chỉ lỗi nằm trong danh sách cho phép
            // mới được kích hoạt recovery.
            if (AOIReset::ClickReset(true))
            {
                AOILogger::Info(
                    "Allowed error detected."
                );

                AOILogger::Info(
                    "First popup RESET clicked."
                );

                // Khóa chu kỳ ngay lập tức.
                recoveryCycleActive = true;

                Sleep(AOIConfig::POPUP_CLICK_COOLDOWN_MS);

                // ------------------------------------------------
                // Connect to Server
                // ------------------------------------------------

                serverSocket = ConnectToServer(serverIP);

                if (serverSocket == INVALID_SOCKET)
                {
                    AOILogger::Error(
                        "Cannot contact Server. "
                        "Starting a new monitoring cycle."
                    );

                    recoveryCycleActive = false;
                    launchWaitCompleted = false;
                    startPending = false;

                    continue;
                }

                // ------------------------------------------------
                // Send RECOVER only once
                // ------------------------------------------------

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

                    // Send thất bại: kết thúc chu kỳ hiện tại.
                    recoveryCycleActive = false;
                    launchWaitCompleted = false;
                    startPending = false;

                    continue;
                }

                AOILogger::Info(
                    "RECOVER sent to Server."
                );

                // ------------------------------------------------
                // Reset response state
                // ------------------------------------------------

                g_responseReceived = false;
                g_receiverFinished = false;

                {
                    std::lock_guard<std::mutex> lock(g_responseMutex);
                    g_serverResponse.clear();
                }

                // ------------------------------------------------
                // Start receiver thread
                // ------------------------------------------------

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
            // ------------------------------------------------
            // Continue monitoring additional popups
            // ------------------------------------------------

            if (!g_responseReceived && !g_receiverFinished)
            {
                MonitorAdditionalPopups();
            }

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

                // Receiver đã hoàn tất trước khi g_responseReceived
                // được đặt true.
                CloseServerConnection(
                    serverSocket,
                    receiverThread
                );

                // ------------------------------------------------
                // Server successfully launched AOI Launcher
                // ------------------------------------------------

                if (response == "LAUNCH_OK")
                {
                    AOILogger::Info(
                        "AOI Launcher launched successfully."
                    );

                    WaitForLauncherWhileMonitoring();

                    launchWaitCompleted = true;
                    startPending = true;

                    AOILogger::Info(
                        "Launcher ready. Preparing F4X START."
                    );
                }
                else if (response == "RECOVERY_FAILED")
                {
                    AOILogger::Error(
                        "Server recovery failed. Starting a new monitoring cycle."
                    );

                    // Không thực hiện START.
                    startPending = false;

                    // Mở khóa chu kỳ hiện tại.
                    recoveryCycleActive = false;
                    launchWaitCompleted = false;

                    AOILogger::Info(
                        "Recovery cycle reset. Monitoring for the next allowed error."
                    );
                }
                else
                {
                    AOILogger::Error(
                        "Unexpected Server response: " + response
                    );

                    // Response không hợp lệ: kết thúc chu kỳ hiện tại.
                    startPending = false;
                    recoveryCycleActive = false;
                    launchWaitCompleted = false;

                    AOILogger::Info(
                        "Recovery cycle reset. Monitoring for the next allowed error."
                    );
                }
            }

            // =================================================
            // STATE 2.2: SERVER DISCONNECTED
            // =================================================

            if (!g_responseReceived &&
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

                // Mất kết nối/không nhận được phản hồi:
                // kết thúc chu kỳ và quay lại giám sát từ đầu.
                startPending = false;
                recoveryCycleActive = false;
                launchWaitCompleted = false;

                AOILogger::Info(
                    "Recovery cycle reset. Monitoring for the next allowed error."
                );
            }

            // =================================================
            // STATE 3: WAITING FOR F4X START
            // =================================================

            if (launchWaitCompleted && startPending)
            {
                // --------------------------------------------
                // Kiểm tra popup trước khi click START.
                // Nếu có popup thì RESET và chưa START.
                // --------------------------------------------

                if (MonitorAdditionalPopups())
                {
                    AOILogger::Info(
                        "Popup handled. START postponed."
                    );
                }
                else
                {
                    // ----------------------------------------
                    // Click F4X START
                    // ----------------------------------------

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

                        // Không tiếp tục thử click START.
                        startPending = false;

                        // Mở khóa chu kỳ hiện tại.
                        recoveryCycleActive = false;
                        launchWaitCompleted = false;
                    }
                }
            }

        }

        // ----------------------------------------------------
        // Monitoring interval
        // ----------------------------------------------------

        Sleep(AOIConfig::CLIENT_MONITOR_INTERVAL_MS);
    }

    // Chương trình chạy liên tục nên thông thường không tới đây.
    CloseServerConnection(
        serverSocket,
        receiverThread
    );

    WSACleanup();

    return 0;
}
