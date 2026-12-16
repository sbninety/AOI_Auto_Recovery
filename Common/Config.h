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

    // Khoảng nghỉ giữa hai lần quét popup
    constexpr int CLIENT_MONITOR_INTERVAL_MS = 700;

    // Chờ AOI xử lý sau khi nhấn RESET
    constexpr int POPUP_CLICK_COOLDOWN_MS = 1500;

    // Chế độ mô phỏng
    constexpr bool SIMULATION_MODE = true;
}
