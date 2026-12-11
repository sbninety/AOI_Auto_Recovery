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

#pragma comment(lib, "Ws2_32.lib")

std::atomic<bool> g_recoveryRunning(false);

void WaitSeconds(int seconds)
{
    std::this_thread::sleep_for(
        std::chrono::seconds(seconds)
    );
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

    if (!g_recoveryRunning.compare_exchange_strong(expected, true))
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

    // STEP 1: Close All
    AOILogger::Simulation("CLICK: Close All");

    // STEP 2: Wait for popup
    AOILogger::Info(
        "Waiting for confirmation popup..."
    );

    WaitSeconds(AOIConfig::POPUP_WAIT_SECONDS);

    // STEP 3: Click Yes
    AOILogger::Simulation(
        "POPUP DETECTED: Confirmation dialog"
    );

    AOILogger::Simulation("CLICK: Yes");

    // STEP 4: Wait 10 seconds
    AOILogger::Info(
        "Waiting 10 seconds after confirmation..."
    );

    WaitSeconds(AOIConfig::CLOSE_ALL_WAIT_SECONDS);

    // STEP 5: Launch
    AOILogger::Simulation("CLICK: Launch");

    // STEP 6: Notify Client
    if (AOINetwork::SendLine(
        clientSocket,
        "LAUNCH_OK"))
    {
        AOILogger::Info(
            "Launch completed. Client notified."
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
