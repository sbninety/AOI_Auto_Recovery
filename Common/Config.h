#pragma once

namespace AOIConfig
{
    constexpr unsigned short SERVER_PORT = 8765;

    // Chờ popup xuất hiện sau Close All
    constexpr int POPUP_WAIT_SECONDS = 2;

    // Chờ sau khi nhấn Yes
    constexpr int CLOSE_ALL_WAIT_SECONDS = 10;

    // Chờ sau Launch
    constexpr int LAUNCH_WAIT_SECONDS = 20;

    // Chế độ mô phỏng
    constexpr bool SIMULATION_MODE = true;
}
