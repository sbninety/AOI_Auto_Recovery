#pragma once

#include <iostream>
#include <string>
#include <mutex>

namespace AOILogger
{
    using LogCallback = void(*)(const std::string&);

    inline std::mutex& GetCallbackMutex()
    {
        static std::mutex mutex;
        return mutex;
    }

    inline LogCallback& GetCallback()
    {
        static LogCallback callback = nullptr;
        return callback;
    }

    inline void SetCallback(LogCallback callback)
    {
        std::lock_guard<std::mutex> lock(
            GetCallbackMutex()
        );

        GetCallback() = callback;
    }

    inline void Write(
        const std::string& level,
        const std::string& message)
    {
        std::string fullMessage =
            "[" + level + "] " + message;

        std::cout << fullMessage << std::endl;

        std::lock_guard<std::mutex> lock(
            GetCallbackMutex()
        );

        if (GetCallback())
            GetCallback()(fullMessage);
    }

    inline void Info(const std::string& message)
    {
        Write("INFO", message);
    }

    inline void Error(const std::string& message)
    {
        Write("ERROR", message);
    }

    inline void Warning(const std::string& message)
    {
        Write("WARNING", message);
    }

    inline void Simulation(const std::string& message)
    {
        Write("SIMULATION", message);
    }
}
