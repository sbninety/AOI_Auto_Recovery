#pragma once

#include <winsock2.h>
#include <string>

namespace AOINetwork
{
    inline bool SendLine(
        SOCKET socket,
        const std::string& message)
    {
        const std::string data = message + "\n";
        size_t sent = 0;

        while (sent < data.size())
        {
            int result = send(
                socket,
                data.data() + sent,
                static_cast<int>(data.size() - sent),
                0
            );

            if (result <= 0)
                return false;

            sent += result;
        }

        return true;
    }

    inline bool ReceiveLine(
        SOCKET socket,
        std::string& message)
    {
        message.clear();

        char ch;

        while (message.size() < 128)
        {
            int result = recv(socket, &ch, 1, 0);

            if (result <= 0)
                return false;

            if (ch == '\n')
                return true;

            if (ch != '\r')
                message += ch;
        }

        return false;
    }
}
