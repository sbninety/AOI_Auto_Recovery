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
#include "AoiReset.h"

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
    serverAddress.sin_port = htons(AOIConfig::SERVER_PORT);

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
        "Connecting to server " + std::string(serverIP)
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

    AOILogger::Info("Connected to server.");
    return true;
}

int main(int argc, char* argv[])
{
    if (argc < 2)
    {
        std::cout
            << "Usage: AOIRecoveryClient.exe SERVER_IP\n";

        system("pause");
        return 1;
    }

    WSADATA wsaData{};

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

    // Hiện tại dùng Enter để mô phỏng tín hiệu phát hiện lỗi.
    AOILogger::Info("Waiting for Grab Timeout...");

    std::cout
        << "Press ENTER when Grab Timeout appears.\n";

    std::cin.get();

    // STEP 1: Tìm đúng popup và nhấn RESET.
    AOILogger::Info(
        "Searching for Vision 1 Grab Timeout..."
    );

    if (!AOIReset::ClickReset())
    {
        AOILogger::Error(
            "Cannot detect or click Grab Timeout RESET."
        );

        closesocket(clientSocket);
        WSACleanup();
        system("pause");
        return 1;
    }

    AOILogger::Info("RESET clicked successfully.");

    // STEP 2: Chỉ gửi RECOVER sau khi Reset thành công.
    AOILogger::Info("Sending RECOVER command...");

    if (!AOINetwork::SendLine(clientSocket, "RECOVER"))
    {
        AOILogger::Error("Failed to send RECOVER.");

        closesocket(clientSocket);
        WSACleanup();
        return 1;
    }

    // STEP 3: Chờ Server hoàn tất Launch.
    std::string response;

    AOILogger::Info(
        "Waiting for server Launch confirmation..."
    );

    if (!AOINetwork::ReceiveLine(clientSocket, response))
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

    // STEP 4: Chờ 20 giây.
    AOILogger::Info("Waiting 20 seconds before Start...");

    std::this_thread::sleep_for(
        std::chrono::seconds(
            AOIConfig::LAUNCH_WAIT_SECONDS
        )
    );

    // STEP 5: Phần Start sẽ tích hợp ở bước tiếp theo.
    AOILogger::Simulation("START action is not implemented yet.");

    closesocket(clientSocket);
    WSACleanup();

    system("pause");
    return 0;
}
