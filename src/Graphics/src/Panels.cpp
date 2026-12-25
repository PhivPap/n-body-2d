#include "Graphics/Panels.hpp"

#include <cmath>
#include <limits>
#include <span>

#include "Render/Colors.hpp"
#include "Render/Grid.hpp"


Panels::Panels(const Config& cfg, const Options& options,
        std::optional<std::chrono::sys_seconds> epoch, std::optional<double> timestep_max_s,
        bool uses_tree)
        : options(options) {
    using Corner = PanelManager::Position;
    manager.register_panel(&config, Corner::TOP_LEFT, &options.config_panel);
    manager.register_panel(&stats, Corner::TOP_LEFT, &options.stats_panel);
    manager.register_panel(&commands, Corner::TOP_RIGHT, &options.commands_panel);
    manager.register_panel(&inspector, Corner::TOP_RIGHT, &options.inspector_panel);
    manager.register_panel(&messages, Corner::BOTTOM_RIGHT, &options.messages_panel);
    manager.register_panel(&legend, Corner::BOTTOM_LEFT, &options.legend_panel);

    using SimType = Config::Simulation::SimType;
    using Realism = Config::Simulation::Realism;
    ConfigDisplayedData& data = config.data();
    data.timestep_s = cfg.sim.timestep;
    data.timestep_max_s = timestep_max_s;
    // A tree's theta, unless the GPU sums the pulls of few bodies with a mass directly
    data.algorithm = cfg.sim.simtype_str;
    if (cfg.sim.simtype != SimType::ALL_PAIRS && !uses_tree) {
        data.algorithm += " (direct)";
    }
    data.theta = cfg.sim.theta;
    data.show_theta = uses_tree;
    data.softening_factor = cfg.sim.softening_factor;
    data.softening_length_m = cfg.sim.softening_length_m;
    data.threads = cfg.sim.threads;
    data.show_threads = cfg.sim.simtype == SimType::BARNES_HUT;
    for (const Realism::Option& option : Realism::OPTIONS) {
        if (cfg.sim.realism.*option.on) {
            data.realism.emplace_back(option.name);
        }
    }
    data.extra_force_interval = cfg.sim.realism.extra_force_interval;
    data.fov_deg = cfg.graphics.camera.fov_deg;
    data.vsync = cfg.graphics.vsync_enabled;
    data.max_fps = cfg.graphics.fps;

    stats.data().simulation_rate = std::numeric_limits<double>::quiet_NaN();
    stats.data().epoch = epoch;
}

void Panels::set_paused(bool paused) {
    stats.data().paused = paused;
}

bool Panels::set_timestep(double timestep_s) {
    config.data().timestep_s = timestep_s;
    return config.data().timestep_limited();
}

void Panels::update_simulation(const SimulationStats& simulation) {
    StatsDisplayedData& data = stats.data();
    data.iteration = simulation.iteration;
    data.iter_per_sec = simulation.ips;
    data.frame = frames;
    data.fps = fps.get_mean<float>();
    data.elapsed_s = simulation.real_elapsed_s;
    data.simulated_time_s = simulation.simulated_elapsed_s;
    data.simulation_rate = simulation.ips * simulation.timestep_s;
}

// The config panel's camera, and the grid's spacing where it looks at the plane: what the wheel,
// P and R change. In flight its speed replaces its distance, and the flight keys show.
void Panels::update_camera(const CameraRig& rig) {
    ConfigDisplayedData& data = config.data();
    const Camera& camera = rig.camera();
    data.projection = projection_name(camera.view().kind);
    data.camera_distance_m = camera.view().distance_m;
    data.flight_speed_m_s = rig.flight_speed();
    const std::optional<double> grid_scale = GridMath::view_scale(camera.projection());
    data.grid_spacing_m = grid_scale ? std::optional(std::pow(
                                               Constants::Graphics::GRID_SPACING_FACTOR,
                                               GridMath::full_level(*grid_scale)))
                                     : std::nullopt;
    data.window_px = sf::Vector2<uint32_t>(camera.window_size());
    data.follow = rig.name(rig.followed());
    data.track = rig.name(rig.tracked());
    commands.set_flight(rig.is_flying());
}

void Panels::update_selection(const Bodies& bodies,
        const std::optional<Selector::SelectionStats>& selection,
        const std::optional<Orbit::BodyOrbit>& orbit) {
    InspectorDisplayedData& data = inspector.data();
    data = {};
    if (!selection) {
        return;
    }
    data.count = selection->n;
    data.body = bodies.id(selection->heaviest);
    data.mass_kg = selection->total_mass;
    data.position_m = selection->center_of_mass;
    data.velocity_m_s = selection->weighted_velocity;
    if (!orbit) {
        return;
    }
    const Orbit::Elements& el = orbit->elements;
    const auto closed = [&el](double x) { return el.closed() ? std::optional(x) : std::nullopt; };
    data.orbit = InspectorDisplayedData::Orbit{
            .attractor = bodies.id(orbit->attractor.primary),
            .inner_count = orbit->attractor.inner_count,
            .distance_m = el.distance,
            .relative_speed_m_s = el.speed,
            .eccentricity = el.eccentricity,
            .periapsis_m = el.periapsis,
            .semi_major_axis_m = closed(el.semi_major_axis),
            .apoapsis_m = closed(el.apoapsis),
            .period_s = closed(el.period),
            .excess_speed_m_s = el.closed() ? std::nullopt : std::optional(el.excess_speed),
            .time_to_periapsis_s = std::isfinite(el.time_to_periapsis)
                                           ? std::optional(el.time_to_periapsis)
                                           : std::nullopt,
            .inclination_rad = el.inclination,
            .equator_inclination_rad = orbit->equator_inclination,
            .ascending_node_rad = el.ascending_node,
            .argument_of_periapsis_rad = el.argument_of_periapsis,
            .retrograde = orbit->retrograde,
            .satellite_count = orbit->satellite_count};
}

// The groups' rows, and the mode's gradient and its scale
void Panels::update_legend(const RenderGroups& groups, float velocity_scale) {
    using namespace Constants::Graphics;
    using ColorMode = Config::Graphics::ColorMode;
    const ColorMode mode = options.color_mode;
    LegendDisplayedData& data = legend.data();
    data.rows.clear();
    for (const uint32_t g : groups.legend()) {
        const RenderGroup& group = groups.groups()[g];
        data.rows.push_back({.name = group.name, .count = group.count,
                .swatch = Colors::display_hue(Colors::to_linear(group.color)),
                .hidden = !group.visible});
    }
    // The bodies' colours at full brightness, as the ramps give them
    constexpr int GRADIENT_SAMPLES = 32;
    data.gradient.clear();
    if (mode != ColorMode::WHITE && mode != ColorMode::GROUPS) {
        const std::span<const sf::Color> ramp = mode == ColorMode::SPEED
                                                        ? std::span<const sf::Color>(SPEED_STOPS)
                                                        : std::span<const sf::Color>(DOPPLER_STOPS);
        for (int k = 0; k < GRADIENT_SAMPLES; k++) {
            const float t = static_cast<float>(k) / (GRADIENT_SAMPLES - 1);
            data.gradient.push_back(mode == ColorMode::DENSITY
                            ? Colors::ramp_display(DENSITY_STOPS, t)
                            : Colors::display_hue(Colors::ramp_linear(ramp, t)));
        }
    }
    const std::string speed = LegendFormat::speed(velocity_scale);
    data.scale = mode == ColorMode::SPEED     ? "0 – " + speed
                 : mode == ColorMode::DOPPLER ? "±" + speed + " (red recedes)"
                 : mode == ColorMode::DENSITY ? "low – high"
                                              : "";
}

void Panels::count_frame(uint64_t frames, double time_s, const ActionLog& log) {
    if (!count_rate_limiter.due(time_s)) {
        return;
    }
    if (this->frames > 0 && time_s > frames_s) {
        fps.register_value(static_cast<float>((frames - this->frames) / (time_s - frames_s)));
    }
    this->frames = frames;
    frames_s = time_s;
    messages.data() = log.entries();
}

void Panels::draw(sf::Vector2f window_size) {
    manager.draw(window_size);
}
