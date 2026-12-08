
#define WIN32_LEAN_AND_MEAN

#include <winsock2.h>
#include <ws2tcpip.h>

#include <iostream>
#include <string>
#include <thread>
#include <chrono>

#include "../Common/Config.h"
#include "../Common/Network.h"
#include "../Common/Logger.h"

#pragma comment(lib, "Ws2_32.lib")

int main(int argc, char* argv[])
{
    if (argc < 2)
    {
        AOILogger::Error("Missing server IP.");

        std::cout
            << "Usage: AOIRecoveryClient.exe SERVER_IP\n";

        system("pause");
        return 1;
    }

    WSADATA wsaData;

    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0)
    {
        AOILogger::Error("WSAStartup failed.");
        return 1;
    }

    SOCKET clientSocket = socket(
        AF_INET,
        SOCK_STREAM,
        IPPROTO_TCP
    );

    if (clientSocket == INVALID_SOCKET)
    {
        AOILogger::Error("Cannot create client socket.");
        WSACleanup();
        return 1;
    }

    sockaddr_in serverAddress{};

    serverAddress.sin_family = AF_INET;

    serverAddress.sin_port = htons(
        AOIConfig::SERVER_PORT
    );

    if (InetPtonA(
        AF_INET,
        argv[1],
        &serverAddress.sin_addr
    ) != 1)
    {
        AOILogger::Error("Invalid server IP.");

        closesocket(clientSocket);
        WSACleanup();

        return 1;
    }

    AOILogger::Info(
        "Connecting to server " +
        std::string(argv[1])
    );

    if (connect(
        clientSocket,
        reinterpret_cast<sockaddr*>(&serverAddress),
        sizeof(serverAddress)
    ) == SOCKET_ERROR)
    {
        AOILogger::Error("Connection failed.");

        closesocket(clientSocket);
        WSACleanup();

        system("pause");
        return 1;
    }

    AOILogger::Info("Connected successfully.");

    std::cout
        << "\nPress ENTER to simulate Grab Timeout...\n";

    std::cin.get();

    AOILogger::Info("Sending RECOVER command...");

    if (!AOINetwork::SendLine(
        clientSocket,
        "RECOVER"))
    {
        AOILogger::Error("Send failed.");

        closesocket(clientSocket);
        WSACleanup();

        return 1;
    }

    std::string response;

    if (!AOINetwork::ReceiveLine(
        clientSocket,
        response))
    {
        AOILogger::Error("No response from server.");

        closesocket(clientSocket);
        WSACleanup();

        return 1;
    }

    if (response == "RECOVERY_BUSY")
    {
        AOILogger::Error(
            "Server is already processing recovery."
        );

        closesocket(clientSocket);
        WSACleanup();

        return 1;
    }

    if (response != "LAUNCH_OK")
    {
        AOILogger::Error(
            "Unexpected server response: " + response
        );

        closesocket(clientSocket);
        WSACleanup();

        return 1;
    }

    AOILogger::Info("Server confirmed Launch.");

    AOILogger::Info(
        "Waiting " +
        std::to_string(
            AOIConfig::LAUNCH_WAIT_SECONDS
        ) +
        " seconds..."
    );

    std::this_thread::sleep_for(
        std::chrono::seconds(
            AOIConfig::LAUNCH_WAIT_SECONDS
        )
    );

    if (AOIConfig::SIMULATION_MODE)
    {
        AOILogger::Simulation("Reset Grab Timeout");
        AOILogger::Simulation("Start AOI");
    }

    AOILogger::Info("Recovery simulation completed.");

    closesocket(clientSocket);
    WSACleanup();

    system("pause");

    return 0;
}
