#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>

#include "Config/Config.hpp"
#include "Constants/Constants.hpp"


// How the view is shown: what the keys switch and step while it runs. What draws reads them here,
// and so do the panels, and scripts and tests (ViewState).
//
// To add one that is on or off: here, a member and its row in TOGGLES, and its key in Keys.hpp.
// Then what it switches reads it. What else has to happen as it is switched goes into
// Graphics::toggle(). To show it, a row in ConfigPanel.cpp or LegendPanel.cpp, and the key in
// CommandsPanel.cpp and in the README.
struct Options {
    bool grid = false;
    bool labels = false;
    bool named_orbits = false;
    bool mass_sizes = false;  // the named bodies' markers by their masses
    bool selection_highlight = false;
    bool selection_center_of_mass = false;
    bool selection_orbit = false;
    bool bloom = false;
    bool sunlit = true;  // else every body glows (Lighting.hpp)
    bool commands_panel = false, config_panel = false, stats_panel = false, messages_panel = false,
         inspector_panel = false, legend_panel = false;

    Config::Graphics::ColorMode color_mode;
    double exposure_ev;
    std::optional<float> locked_white{};  // the white point, bodies/px in absolute terms
    int stretch_steps = 0;                // faint light lifted STRETCH_FACTOR times a step
    uint8_t body_diameter_px = Constants::Graphics::INIT_BODY_PIXEL_DIAMETER;
    std::chrono::duration<double> trails_fade;

    explicit Options(const Config::Graphics& cfg);
};

// An option that is on or off
struct Toggle {
    bool Options::* on;
    std::string_view name;            // in the state that scripts and tests get
    std::string_view label;           // in the message that it was switched, "" for none
    bool Config::Graphics::* config;  // its start; null: not in the config, it starts as declared
};

constexpr Toggle TOGGLES[] = {
        {&Options::grid, "grid", "Grid", &Config::Graphics::show_grid},
        {&Options::labels, "labels", "Labels", &Config::Graphics::named_bodies_show_labels},
        {&Options::named_orbits, "named_orbits", "Named orbits", nullptr},
        {&Options::mass_sizes, "mass_sizes", "Mass-scaled markers",
                &Config::Graphics::named_bodies_scale_by_mass},
        {&Options::selection_highlight, "selection_highlight", "Selection overlay",
                &Config::Graphics::selection_show},
        {&Options::selection_center_of_mass, "selection_center_of_mass", "CoM marker",
                &Config::Graphics::selection_show_center_of_mass},
        {&Options::selection_orbit, "selection_orbit", "Selection orbit",
                &Config::Graphics::selection_show_orbit},
        {&Options::bloom, "bloom", "Bloom", &Config::Graphics::bloom},
        {&Options::sunlit, "sunlit", "", nullptr},  // its own message: Graphics::toggle()
        {&Options::commands_panel, "commands_panel", "", &Config::Graphics::show_commands_panel},
        {&Options::config_panel, "config_panel", "", &Config::Graphics::show_config_panel},
        {&Options::stats_panel, "stats_panel", "", &Config::Graphics::show_stats_panel},
        {&Options::messages_panel, "messages_panel", "", &Config::Graphics::show_action_log_panel},
        {&Options::inspector_panel, "inspector_panel", "",
                &Config::Graphics::show_inspector_panel},
        {&Options::legend_panel, "legend_panel", "", &Config::Graphics::show_legend_panel}};

inline Options::Options(const Config::Graphics& cfg)
        : color_mode(cfg.color_mode), exposure_ev(cfg.exposure_ev), trails_fade(cfg.trails_fade) {
    for (const Toggle& toggle : TOGGLES) {
        if (toggle.config) {
            this->*toggle.on = cfg.*toggle.config;
        }
    }
}
