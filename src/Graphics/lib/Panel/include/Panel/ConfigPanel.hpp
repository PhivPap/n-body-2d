#pragma once

#include <optional>
#include <string>
#include <vector>

#include "Panel.hpp"


struct ConfigDisplayedData {
    double timestep_s;
    // The scenario's largest timestep, if it has one: from it on the timestep shows as a warning
    std::optional<double> timestep_max_s;
    std::string algorithm;
    double theta;
    bool show_theta;
    std::optional<double> softening_factor;
    std::optional<double> softening_length_m;
    uint32_t threads;
    bool show_threads;
    std::vector<std::string> realism;  // the realism options on
    uint32_t extra_force_interval;
    std::string projection;
    double camera_distance_m;
    std::optional<double> flight_speed_m_s;  // in flight, shown instead of the distance
    double fov_deg;
    sf::Vector2<uint32_t> window_px;
    bool vsync;
    bool grid;
    // Of the grid's lines at full weight where the camera looks at the plane; none with the eye
    // in it
    std::optional<double> grid_spacing_m;
    uint32_t max_fps;
    std::string follow;  // what the camera follows and what it tracks: "" for nothing
    std::string track;
    bool selection_show;
    bool selection_show_center_of_mass;
    bool selection_show_orbit;
    bool show_labels;
    bool show_named_orbits;
    uint32_t body_diameter_px;
    bool scale_named_by_mass;

    bool timestep_limited() const {
        return timestep_max_s && timestep_s >= *timestep_max_s;
    }
};

class ConfigPanel : public DataPanel<ConfigDisplayedData> {
public:
    ConfigPanel(float width);

private:
    void draw_contents() override;
};
