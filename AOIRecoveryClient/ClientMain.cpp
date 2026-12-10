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

bool ConnectToServer(
    const char* serverIP,
    SOCKET& clientSocket)
{
    clientSocket = socket(
        AF_INET,
        SOCK_STREAM,
        IPPROTO_TCP
    );

    if (clientSocket == INVALID_SOCKET)
    {
        AOILogger::Error("Cannot create socket.");
        return false;
    }

    sockaddr_in serverAddress{};

    serverAddress.sin_family = AF_INET;

    serverAddress.sin_port = htons(
        AOIConfig::SERVER_PORT
    );

    if (InetPtonA(
        AF_INET,
        serverIP,
        &serverAddress.sin_addr
    ) != 1)
    {
        AOILogger::Error("Invalid server IP.");
        return false;
    }

    AOILogger::Info(
        "Connecting to server " +
        std::string(serverIP)
    );

    if (connect(
        clientSocket,
        reinterpret_cast<sockaddr*>(&serverAddress),
        sizeof(serverAddress)
    ) == SOCKET_ERROR)
    {
        AOILogger::Error("Connection failed.");
        return false;
    }

    AOILogger::Info("Connected successfully.");

    return true;
}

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

    SOCKET clientSocket = INVALID_SOCKET;

    if (!ConnectToServer(argv[1], clientSocket))
    {
        if (clientSocket != INVALID_SOCKET)
            closesocket(clientSocket);

        WSACleanup();
        system("pause");

        return 1;
    }

    // STEP 1: Detect Grab Timeout
    std::cout << "\n";
    AOILogger::Info(
        "Waiting for Grab Timeout simulation..."
    );

    std::cout
        << "Press ENTER to simulate Grab Timeout.\n";

    std::cin.get();

    // STEP 2: Reset first
    if (AOIConfig::SIMULATION_MODE)
    {
        AOILogger::Simulation(
            "CLICK: Reset Grab Timeout"
        );
    }

    // STEP 3: Send recovery command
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

    // STEP 4: Wait for server
    std::string response;

    AOILogger::Info(
        "Waiting for server to complete Launch..."
    );

    if (!AOINetwork::ReceiveLine(
        clientSocket,
        response))
    {
        AOILogger::Error("No response from server.");

        closesocket(clientSocket);
        WSACleanup();

        return 1;
    }

    if (response != "LAUNCH_OK")
    {
        AOILogger::Error(
            "Recovery failed: " + response
        );

        closesocket(clientSocket);
        WSACleanup();

        return 1;
    }

    AOILogger::Info("Server confirmed Launch.");

    // STEP 5: Wait 20 seconds
    AOILogger::Info(
        "Waiting 20 seconds before Start..."
    );

    std::this_thread::sleep_for(
        std::chrono::seconds(
            AOIConfig::LAUNCH_WAIT_SECONDS
        )
    );

    // STEP 6: Start AOI
    if (AOIConfig::SIMULATION_MODE)
    {
        AOILogger::Simulation(
            "CLICK: Start AOI"
        );
    }

    AOILogger::Info(
        "Recovery simulation completed."
    );

    closesocket(clientSocket);
    WSACleanup();

    system("pause");

    return 0;
}
