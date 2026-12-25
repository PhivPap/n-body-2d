#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

#include "ActionLog/ActionLog.hpp"
#include "Body/Body.hpp"
#include "BufferedMeanCalculator/BufferedMeanCalculator.hpp"
#include "CameraRig/CameraRig.hpp"
#include "Config/Config.hpp"
#include "Constants/Constants.hpp"
#include "Options/Options.hpp"
#include "Orbit/Orbit.hpp"
#include "Panel/ActionLogPanel.hpp"
#include "Panel/CommandsPanel.hpp"
#include "Panel/ConfigPanel.hpp"
#include "Panel/InspectorPanel.hpp"
#include "Panel/LegendPanel.hpp"
#include "Panel/PanelManager.hpp"
#include "Panel/StatsPanel.hpp"
#include "RLCaller/RLCaller.hpp"
#include "Render/RenderGroups.hpp"
#include "Selector/Selector.hpp"


// The panels over the view, and what they show. The options they read themselves; the rest is as
// of the last call that gave it: when it changed, and at the panels' rate.
class Panels {
public:
    struct SimulationStats {
        uint64_t iteration;
        float ips;
        double real_elapsed_s;
        double simulated_elapsed_s;
        double timestep_s;
    };

    // `epoch`: the date the simulation starts at, if it has one; `timestep_max_s`: the scenario's
    // largest timestep, if it has one, from which on the timestep shows as a warning;
    // `uses_tree`: whether the pulls go through a tree, whose theta then shows
    Panels(const Config& cfg, const Options& options,
            std::optional<std::chrono::sys_seconds> epoch, std::optional<double> timestep_max_s,
            bool uses_tree);

    void set_paused(bool paused);
    bool set_timestep(double timestep_s);  // whether it is the scenario's largest, or beyond
    void update_simulation(const SimulationStats& simulation);
    void update_camera(const CameraRig& rig);
    // The inspector: `selection`, the selected bodies' stats, if there are any, and `orbit`, a
    // single one's, if it has one
    void update_selection(const Bodies& bodies,
            const std::optional<Selector::SelectionStats>& selection,
            const std::optional<Orbit::BodyOrbit>& orbit);
    // The legend: `velocity_scale`, that of the velocity modes' gradients [m/s]
    void update_legend(const RenderGroups& groups, float velocity_scale);
    // After each frame: how many were drawn, and the messages there are
    void count_frame(uint64_t frames, double time_s, const ActionLog& log);
    void draw(sf::Vector2f window_size);

private:
    const Options& options;
    PanelManager manager;
    ConfigPanel config{Constants::Graphics::CONFIG_PANEL_WIDTH, options};
    StatsPanel stats{Constants::Graphics::STATS_PANEL_WIDTH};
    CommandsPanel commands{Constants::Graphics::COMMANDS_PANEL_WIDTH};
    InspectorPanel inspector{Constants::Graphics::INSPECTOR_PANEL_WIDTH};
    ActionLogPanel messages{Constants::Graphics::COMMANDS_PANEL_WIDTH};
    LegendPanel legend{Constants::Graphics::LEGEND_PANEL_WIDTH, options};
    // The frames as last counted, for the stats panel
    uint64_t frames = 0;
    double frames_s = 0.0;  // when that was
    BufferedMeanCalculator<float, 60> fps{};
    RateLimiter count_rate_limiter{Constants::Graphics::STATS_UPDATE_TIMER};
};
