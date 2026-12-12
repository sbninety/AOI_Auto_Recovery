
#define WIN32_LEAN_AND_MEAN

#include <winsock2.h>
#include <ws2tcpip.h>

#include <iostream>
#include <string>
#include <thread>
#include <chrono>
#include <atomic>

#include "../Common/Config.h"
#include "../Common/Network.h"
#include "../Common/Logger.h"
#include "LauncherAutomation.h"

#pragma comment(lib, "Ws2_32.lib")

std::atomic<bool> g_recoveryRunning(false);

void WaitSeconds(int seconds)
{
    std::this_thread::sleep_for(
        std::chrono::seconds(seconds)
    );
}

bool SendFailure(SOCKET clientSocket, const std::string& reason)
{
    AOILogger::Error(reason);

    AOINetwork::SendLine(
        clientSocket,
        "RECOVERY_FAILED"
    );

    return false;
}

bool ExecuteRealRecovery()
{
    AOILogger::Info("Searching AOI Software Launcher...");

    HWND launcher = AOILauncher::FindWindowByTitle(
        L"AOI Software Launcher"
    );

    if (!launcher)
    {
        AOILogger::Error("AOI Launcher window not found.");
        return false;
    }

    AOILogger::Info("AOI Launcher found.");

    // STEP 1: Click Close All
    AOILogger::Info("Bringing AOI Launcher to foreground...");

    if (!AOILauncher::ClickCloseAll(launcher))
    {
        AOILogger::Error("Failed to click Close All.");
        return false;
    }

    AOILogger::Info("Close All click sent.");

    // STEP 2: Wait for confirmation popup
    AOILogger::Info("Waiting for confirmation popup...");

    HWND popup = nullptr;

    if (!AOILauncher::WaitForPopup(
        launcher,
        popup,
        AOIConfig::POPUP_WAIT_SECONDS))
    {
        AOILogger::Error(
            "Confirmation popup not found."
        );

        return false;
    }

    AOILogger::Info("Confirmation popup detected.");

    // STEP 3: Click Yes
    if (!AOILauncher::ClickYes(popup))
    {
        AOILogger::Error("Failed to click Yes.");
        return false;
    }

    AOILogger::Info("Yes click sent.");

    // STEP 4: Wait until popup closes
    AOILogger::Info("Waiting for confirmation popup to close...");

    if (!AOILauncher::WaitForPopupClosed(
        popup,
        AOIConfig::POPUP_WAIT_SECONDS))
    {
        AOILogger::Error(
            "Confirmation popup did not close."
        );

        return false;
    }

    // STEP 5: Wait configured seconds
    AOILogger::Info(
        "Waiting after Close All confirmation..."
    );

    WaitSeconds(AOIConfig::CLOSE_ALL_WAIT_SECONDS);

    // STEP 6: Find Launcher again and click Launch
    launcher = AOILauncher::FindWindowByTitle(
        L"AOI Software Launcher"
    );

    if (!launcher)
    {
        AOILogger::Error(
            "AOI Launcher disappeared before Launch."
        );

        return false;
    }

    if (!AOILauncher::ClickLaunch(launcher))
    {
        AOILogger::Error("Failed to click Launch.");
        return false;
    }

    AOILogger::Info("Launch click sent.");

    return true;
}

void HandleClient(SOCKET clientSocket)
{
    std::string command;

    if (!AOINetwork::ReceiveLine(clientSocket, command))
    {
        AOILogger::Error("Failed to receive command.");
        closesocket(clientSocket);
        return;
    }

    AOILogger::Info("Received command: " + command);

    if (command != "RECOVER")
    {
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
        AOILogger::Error("Recovery already running.");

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

    // Always execute REAL mouse clicks.
    // SIMULATION_MODE does not disable UI automation.
    AOILogger::Info("Mode: REAL MOUSE CLICK");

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

    // Notify Client only after Launch click was sent.
    if (AOINetwork::SendLine(
        clientSocket,
        "LAUNCH_OK"))
    {
        AOILogger::Info(
            "Launch click sent. Client notified."
        );
    }
    else
    {
        AOILogger::Error(
            "Failed to notify client."
        );
    }

    closesocket(clientSocket);
}

int main()
{
    WSADATA wsaData;

    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0)
    {
        AOILogger::Error("WSAStartup failed.");
        return 1;
    }

    SOCKET serverSocket = socket(
        AF_INET,
        SOCK_STREAM,
        IPPROTO_TCP
    );

    if (serverSocket == INVALID_SOCKET)
    {
        AOILogger::Error("Cannot create socket.");
        WSACleanup();
        return 1;
    }

    sockaddr_in serverAddress{};

    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons(AOIConfig::SERVER_PORT);
    serverAddress.sin_addr.s_addr = INADDR_ANY;

    if (bind(
        serverSocket,
        reinterpret_cast<sockaddr*>(&serverAddress),
        sizeof(serverAddress)
    ) == SOCKET_ERROR)
    {
        AOILogger::Error("Bind failed.");

        closesocket(serverSocket);
        WSACleanup();

        return 1;
    }

    if (listen(serverSocket, SOMAXCONN) == SOCKET_ERROR)
    {
        AOILogger::Error("Listen failed.");

        closesocket(serverSocket);
        WSACleanup();

        return 1;
    }

    AOILogger::Info("==============================");
    AOILogger::Info("AOI RECOVERY SERVER");
    AOILogger::Info("Port: 8765");

    if (AOIConfig::SIMULATION_MODE)
        AOILogger::Info("Mode: SIMULATION");
    else
        AOILogger::Info("Mode: REAL UI AUTOMATION");

    AOILogger::Info("Status: WAITING FOR CLIENT");
    AOILogger::Info("==============================");

    while (true)
    {
        SOCKET clientSocket = accept(
            serverSocket,
            nullptr,
            nullptr
        );

        if (clientSocket == INVALID_SOCKET)
        {
            AOILogger::Error("Accept failed.");
            continue;
        }

        HandleClient(clientSocket);
    }

    closesocket(serverSocket);
    WSACleanup();

    return 0;
}
