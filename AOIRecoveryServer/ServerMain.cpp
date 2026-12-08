
#define WIN32_LEAN_AND_MEAN

#include <winsock2.h>
#include <ws2tcpip.h>

#include <iostream>
#include <string>
#include <thread>
#include <chrono>
#include <atomic>
#include <mutex>

#include "../Common/Config.h"
#include "../Common/Network.h"
#include "../Common/Logger.h"

#pragma comment(lib, "Ws2_32.lib")

std::atomic<bool> g_recoveryRunning(false);
std::mutex g_recoveryMutex;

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
        AOINetwork::SendLine(clientSocket, "INVALID_COMMAND");
        closesocket(clientSocket);
        return;
    }

    bool expected = false;

    if (!g_recoveryRunning.compare_exchange_strong(
        expected, true))
    {
        AOILogger::Error("Recovery is already running.");

        AOINetwork::SendLine(
            clientSocket,
            "RECOVERY_BUSY"
        );

        closesocket(clientSocket);
        return;
    }

    // RAII-style reset to avoid leaving the server busy.
    struct RecoveryGuard
    {
        ~RecoveryGuard()
        {
            g_recoveryRunning.store(false);
        }
    } guard;

    if (AOIConfig::SIMULATION_MODE)
    {
        AOILogger::Simulation("Close all");

        AOILogger::Info(
            "Waiting " +
            std::to_string(
                AOIConfig::CLOSE_ALL_WAIT_SECONDS
            ) +
            " seconds..."
        );

        std::this_thread::sleep_for(
            std::chrono::seconds(
                AOIConfig::CLOSE_ALL_WAIT_SECONDS
            )
        );

        AOILogger::Simulation("Launch");
    }

    if (!AOINetwork::SendLine(
        clientSocket,
        "LAUNCH_OK"))
    {
        AOILogger::Error("Failed to send confirmation.");
    }
    else
    {
        AOILogger::Info("Recovery command completed.");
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
        AOILogger::Error("Cannot create server socket.");
        WSACleanup();
        return 1;
    }

    sockaddr_in serverAddress{};

    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons(
        AOIConfig::SERVER_PORT
    );

    serverAddress.sin_addr.s_addr = INADDR_ANY;

    if (bind(
        serverSocket,
        reinterpret_cast<sockaddr*>(&serverAddress),
        sizeof(serverAddress)
    ) == SOCKET_ERROR)
    {
        AOILogger::Error("Bind failed. Port may be in use.");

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
    AOILogger::Info(
        "Port: " +
        std::to_string(AOIConfig::SERVER_PORT)
    );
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

        // Sequential handling: one client at a time.
        HandleClient(clientSocket);
    }

    closesocket(serverSocket);
    WSACleanup();

    return 0;
}
