#pragma once

#include <chrono>
#include <optional>

#include "Panel.hpp"


struct StatsDisplayedData {
    uint64_t iteration;
    double iter_per_sec;
    uint64_t frame;
    float fps;
    double elapsed_s;
    double simulated_time_s;
    double simulation_rate;
    std::optional<std::chrono::sys_seconds> epoch;  // the start's date (TDB), if it has one
};

class StatsPanel : public DataPanel<StatsDisplayedData> {
public:
    StatsPanel(float width);

private:
    void draw_contents() override;
};
