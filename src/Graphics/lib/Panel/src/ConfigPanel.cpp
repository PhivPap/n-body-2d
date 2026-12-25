#include "Panel/ConfigPanel.hpp"

#include "Logger/Distance.hpp"
#include "Logger/Time.hpp"
#include "Ui/Widgets.hpp"
#include "fmt/format.h"


ConfigPanel::ConfigPanel(float width, const Options& options)
        : DataPanel("Config", "F2", width), options(options) {}

void ConfigPanel::draw_contents() {
    const ConfigDisplayedData& d = displayed_data;
    if (!Ui::begin_rows("##config")) {
        return;
    }
    if (d.timestep_limited()) {
        Ui::warning_row("Timestep", Log::Time::from(d.timestep_s).to_string());
    }
    else {
        Ui::row("Timestep", Log::Time::from(d.timestep_s).to_string());
    }
    Ui::row("Algorithm", d.algorithm);
    if (d.show_theta) {  // the trees'
        Ui::row("Theta", fmt::format("{}", d.theta));
    }
    // As configured: a length or a factor, or none
    if (d.softening_length_m) {
        Ui::row("Softening", *d.softening_length_m > 0.0
                                     ? Log::Distance::from(*d.softening_length_m).to_string()
                                     : "None");
    }
    else {
        const double factor = d.softening_factor.value_or(0.0);
        Ui::row("Softening factor", factor > 0.0 ? fmt::format("{:.5f}", factor) : "None");
    }
    if (d.show_threads) {  // the CPU tree's
        Ui::row("Threads", fmt::format("{}", d.threads));
    }
    // Only while realism options are on: at 1600x900 the legend has room for no more rows
    if (!d.realism.empty()) {
        Ui::list_rows("Realism", d.realism);
        if (d.extra_force_interval > 1) {
            Ui::row("Extra forces", fmt::format("every {} steps", d.extra_force_interval));
        }
    }
    Ui::gap_row();
    Ui::row("Camera", d.projection);
    if (d.flight_speed_m_s) {
        Ui::row("Speed", fmt::format("{}/s", Log::Distance::from(*d.flight_speed_m_s)));
    }
    else {
        Ui::row("Distance", Log::Distance::from(d.camera_distance_m).to_string());
    }
    Ui::row("Field of view", fmt::format("{:g}°", d.fov_deg));
    Ui::row("Follow", d.follow.empty() ? "-" : d.follow);
    Ui::row("Track", d.track.empty() ? "-" : d.track);
    Ui::row("Window", fmt::format("{} × {} px", d.window_px.x, d.window_px.y));
    // One row: the left column has room for no more at 1600x900
    Ui::row("Max FPS", fmt::format("{}{}", d.max_fps, d.vsync ? ", vsync" : ""));
    Ui::flag_row("Grid", options.grid,
            d.grid_spacing_m ? Log::Distance::from(*d.grid_spacing_m).to_string() : "");
    Ui::gap_row();
    Ui::flag_row("Selection", options.selection_highlight);
    Ui::flag_row("Centre of mass", options.selection_center_of_mass);
    Ui::flag_row("Orbit", options.selection_orbit);
    Ui::gap_row();
    Ui::flag_row("Labels", options.labels);
    // One row, as for the frame rate
    Ui::row("Body size", fmt::format("{} px{}", options.body_diameter_px,
                                 options.mass_sizes ? ", markers by mass" : ""));
    Ui::flag_row("Named orbits", options.named_orbits);
    Ui::end_rows();
}
