#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Camera/Camera.hpp"
#include "Config/Config.hpp"
#include "Render/Disc.hpp"
#include "SFML/System/Vector2.hpp"


// What the view shows and how (Graphics::state()), as the tests check it and n-body-drive writes
// it: as of the last frame, but for what the input has changed since. Bodies are given by their
// ids.
struct ViewState {
    // A body with a radius
    struct SizedBody {
        std::string id;
        sf::Vector2f window_px;  // where its centre is
        double depth_m;          // along the view's axis from the eye
        Disc::Look look;
        double radius_px;        // on screen, however it is drawn
    };

    uint64_t frame;  // drawn so far
    sf::Vector2<double> window_px;
    Camera::View view;
    bool flying;
    bool going;             // to the selection, which C and Z start
    uint64_t trail_resets;  // so far: the phosphor's trails started anew
    bool paused;
    std::vector<std::string> selected, followed, tracked;
    std::string hovered;   // "" for none
    bool finding;          // the body finder is open
    double white_point;    // the light that shows white, bodies/px in absolute terms
    bool exposure_locked;
    double exposure_ev;
    int stretch_steps;
    uint8_t body_diameter_px;
    double trails_fade_s;
    Config::Graphics::TrailsFrame trails_frame;
    Config::Graphics::ColorMode color_mode;
    bool grid, labels, named_orbits, mass_sizes;
    bool selection_highlight, selection_center_of_mass, selection_orbit;
    bool bloom, sunlit;
    bool commands_panel, config_panel, stats_panel, messages_panel, inspector_panel, legend_panel;
    std::vector<std::string> hidden_groups;  // of the legend
    std::vector<std::string> messages;       // the live ones, oldest first
    uint64_t discs, world_trail_lines;
    std::vector<SizedBody> sized_bodies;     // by index
};
