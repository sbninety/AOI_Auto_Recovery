#pragma once

#include <iostream>
#include <string>

namespace AOILogger
{
    inline void Info(const std::string& message)
    {
        std::cout << "[INFO] "
            << message << std::endl;
    }

    inline void Error(const std::string& message)
    {
        std::cerr << "[ERROR] "
            << message << std::endl;
    }

    inline void Simulation(const std::string& message)
    {
        std::cout << "[SIMULATION] "
            << message << std::endl;
    }
}
