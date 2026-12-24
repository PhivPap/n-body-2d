#include "Config/Config.hpp"

#include <charconv>
#include <filesystem>
#include <stdexcept>
#include <system_error>

#include "BodyData.hpp"
#include "ConfigKeys.hpp"
#include "Constants/Constants.hpp"
#include "Logger/Logger.hpp"
#include "StopWatch/StopWatch.hpp"

using namespace ConfigKeys;
using SimType = Config::Simulation::SimType;
using Projection = Config::Graphics::Camera::Projection;
using TrailsFrame = Config::Graphics::TrailsFrame;
using ColorMode = Config::Graphics::ColorMode;


constexpr Name<SimType> SIMTYPES[] = {{SimType::ALL_PAIRS, "All Pairs"},
        {SimType::BARNES_HUT, "Barnes-Hut"}, {SimType::BARNES_HUT_GPU, "Barnes-Hut GPU"}};
constexpr Name<Projection> PROJECTIONS[] = {{Projection::PERSPECTIVE, "Perspective"},
        {Projection::ORTHOGRAPHIC, "Orthographic"}};
constexpr Name<TrailsFrame> TRAILS_FRAMES[] = {{TrailsFrame::WORLD, "World"},
        {TrailsFrame::FOLLOWED, "Followed"}};
constexpr Name<ColorMode> COLOR_MODES[] = {{ColorMode::WHITE, "White"},
        {ColorMode::GROUPS, "Groups"}, {ColorMode::SPEED, "Speed"}, {ColorMode::DOPPLER, "Doppler"},
        {ColorMode::DENSITY, "Density"}};

// "#rrggbb" is valid, in either letter case, and sets `color`
static auto hex_color(sf::Color& color) {
    return [&color](const std::string& str) -> std::string {
        uint32_t rgb = 0;
        const char* end = str.data() + str.size();
        if (str.size() == 7 && str[0] == '#'
                && std::from_chars(str.data() + 1, end, rgb, 16).ptr == end) {
            color = sf::Color(rgb << 8 | 0xff);
            return "";
        }
        return fmt::format("`{}` is not #rrggbb", str);
    };
}


// The sections' keys (those of a body's entry are in BodyData.cpp)

static void keys(Config::IO& io, auto&& key) {
    key("universe_infile", io.universe_infile);
    key("universe_outfile", io.universe_outfile);
    key("echo_config", io.echo_config);
    key("echo_bodies", io.echo_bodies);
}

static void keys(Config::Simulation& sim, auto&& key) {
    using namespace Constants::Simulation;
    using Realism = Config::Simulation::Realism;
    key("timestep", sim.timestep, within(TIMESTEP_RANGE));
    key("iterations", sim.iterations);
    key("algorithm", sim.simtype_str, one_of(SIMTYPES, sim.simtype));
    key("theta", sim.theta, within(THETA_RANGE));
    key("softening_factor", sim.softening_factor, within(SOFTENING_FACTOR_RANGE));
    key("softening_length_m", sim.softening_length_m, at_least_0("{} must be >= 0"));
    key("threads", sim.threads, within(THREADS_RANGE));
    for (const Realism::Option& option : Realism::OPTIONS) {
        key(fmt::format("realism.{}", option.name), sim.realism.*option.on);
    }
    key("realism.extra_force_interval", sim.realism.extra_force_interval,
            within(EXTRA_FORCE_INTERVAL_RANGE));
}

static void keys(Config::Graphics::GroupStyle& style, auto&& key) {
    key("color", style.color_str, hex_color(style.color));
    key("brightness", style.brightness, within(Constants::Graphics::GROUP_BRIGHTNESS_RANGE));
    key("radius_m", style.radius_m, above_0("{} must be > 0 and finite"));
    key("albedo", style.albedo, from_0_to(Constants::Simulation::ALBEDO_MAX));
}

static void keys(Config::Graphics& graphics, auto&& key) {
    using namespace Constants::Graphics;
    Config::Graphics::Camera& camera = graphics.camera;
    key("enabled", graphics.enabled);
    key("resolution", graphics.resolution, within(WINDOW_WIDTH_RANGE, WINDOW_HEIGHT_RANGE));
    key("vsync", graphics.vsync_enabled);
    key("fps", graphics.fps, within(FPS_RANGE));
    key("camera.projection", camera.projection_str, one_of(PROJECTIONS, camera.projection));
    key("camera.target_m", camera.target_m);
    key("camera.distance_m", camera.distance_m, within(CAMERA_DISTANCE_RANGE));
    key("camera.yaw_deg", camera.yaw_deg, within(CAMERA_YAW_DEG_RANGE));
    key("camera.pitch_deg", camera.pitch_deg, within(CAMERA_PITCH_DEG_RANGE));
    key("camera.fov_deg", camera.fov_deg, within(CAMERA_FOV_DEG_RANGE));
    key("show_grid", graphics.show_grid);
    key("panel_update_hz", graphics.panel_update_hz, within(PANEL_UPDATE_HZ_RANGE));
    key("show_commands_panel", graphics.show_commands_panel);
    key("show_config_panel", graphics.show_config_panel);
    key("show_stats_panel", graphics.show_stats_panel);
    key("show_action_log_panel", graphics.show_action_log_panel);
    key("show_inspector_panel", graphics.show_inspector_panel);
    key("show_legend_panel", graphics.show_legend_panel);
    key("selection.show", graphics.selection_show);
    key("selection.show_center_of_mass", graphics.selection_show_center_of_mass);
    key("selection.show_orbit", graphics.selection_show_orbit);
    key("named_bodies.show_labels", graphics.named_bodies_show_labels);
    key("named_bodies.scale_by_mass", graphics.named_bodies_scale_by_mass);
    key("trails_fade_time_s", graphics.trails_fade, at_least_0("(={}) must be >= 0"));
    key("trails_frame", graphics.trails_frame_str, one_of(TRAILS_FRAMES, graphics.trails_frame));
    key("render.color_mode", graphics.color_mode_str, one_of(COLOR_MODES, graphics.color_mode));
    key("render.exposure_ev", graphics.exposure_ev, within(EXPOSURE_EV_RANGE));
    key("render.bloom", graphics.bloom);
    key("render.reference_radius_m", graphics.reference_radius_m,
            above_0("(={}) must be > 0 and finite"));
    key("render.groups", graphics.group_styles);
}


static fs::path resolve_infile_path(const fs::path& infile) {
    const fs::path resolved = fs::canonical(infile);
    if (!fs::is_regular_file(resolved)) {
        throw std::runtime_error("Path `" + resolved.string() + "` is not a regular file");
    }
    if (const auto perms = fs::status(resolved).permissions();
            (perms & fs::perms::owner_read) == fs::perms::none) {
        throw std::runtime_error("No read permissions for `" + resolved.string() + "`");
    }
    return resolved;
}

static fs::path resolve_outfile_path(const fs::path& outfile) {
    std::error_code ec;
    if (const fs::path resolved = fs::canonical(outfile, ec); !ec) {
        if (!fs::is_regular_file(resolved)) {
            throw std::runtime_error("Path `" + resolved.string() + "` is not a regular file");
        }
        if (const auto perms = fs::status(resolved).permissions();
                (perms & fs::perms::owner_write) == fs::perms::none) {
            throw std::runtime_error("No write permissions for `" + resolved.string() + "`");
        }
        return resolved;
    }
    const fs::path parent = outfile.parent_path();
    if (const fs::path parent_resolved = fs::canonical(parent, ec); !ec) {
        if (const auto perms = fs::status(parent_resolved).permissions();
                (perms & fs::perms::owner_write) == fs::perms::none) {
            throw std::runtime_error(
                    "No write permissions for parent directory `" + parent_resolved.string() + "`");
        }
        return parent_resolved / outfile.filename();
    }
    else {
        throw std::runtime_error("Cannot resolve parent path of `" + outfile.string() + "`");
    }
}

// Checks a section: its keys' values, and what its list doesn't say, as where the universe's paths
// lead and the rules between keys. Returns whether all of it is valid.
static bool check(Config::IO& io, const Unread& unread) {
    Checker key("Config::IO", unread);
    keys(io, key);
    const auto resolve = [&key](const char* name, fs::path& path, const auto& resolved) {
        if (key.was_read(name)) {
            try {
                path = resolved(path);
            }
            catch (const std::exception& e) {
                key.ok = false;
                Log::error("Config::IO::{}: {}", name, e.what());
            }
        }
    };
    resolve("universe_infile", io.universe_infile, resolve_infile_path);
    resolve("universe_outfile", io.universe_outfile, resolve_outfile_path);
    return key.ok;
}

static bool check(Config::Simulation& sim, const Unread& unread) {
    Checker key("Config::Simulation", unread);
    keys(sim, key);
    if (sim.softening_factor.has_value() == sim.softening_length_m.has_value()) {
        key.error("", "needs exactly one of softening_factor and softening_length_m");
    }
#ifndef NBODY_CUDA
    if (sim.simtype == SimType::BARNES_HUT_GPU) {
        key.error("algorithm", "`{}` needs a build with CUDA", sim.simtype_str);
    }
#endif
    // The trees evaluate the extra forces by slices of the bodies, and the pass between all pairs
    // takes them all
    const Config::Simulation::Realism& realism = sim.realism;
    if (realism.all_pairs_relativity && sim.simtype != SimType::ALL_PAIRS) {
        key.error("realism.all_pairs_relativity", "needs the `{}` algorithm, not `{}`",
                name_of(SimType::ALL_PAIRS, SIMTYPES), sim.simtype_str);
    }
    // The bodies' turning frames and spins live on the host, and the GPU's pass leaves out the
    // tides (ExtraForces::pull())
    for (const auto& [path, on] : {std::pair{"realism.precessing_poles", realism.precessing_poles},
                 {"realism.tesseral", realism.tesseral}, {"realism.tides", realism.tides}}) {
        if (on && sim.simtype == SimType::BARNES_HUT_GPU) {
            key.error(path, "needs the `{}` or `{}` algorithm, not `{}`",
                    name_of(SimType::ALL_PAIRS, SIMTYPES), name_of(SimType::BARNES_HUT, SIMTYPES),
                    sim.simtype_str);
        }
    }
    return key.ok;
}

static bool check(Config::Graphics& graphics, const Unread& unread) {
    Checker key("Config::Graphics", unread);
    keys(graphics, key);
    return key.ok;
}

Config::Config(const fs::path& path) : Config(path, RealismOverrides{}) {}

Config::Config(const fs::path& path, const RealismOverrides& realism)
        : io{}, sim{}, graphics{} {
    const StopWatch sw;
    json config;
    try {
        config = read_object(path);
    }
    catch (const std::exception& e) {
        Log::error("{}", e.what());
        throw std::runtime_error("Failed to parse config: `" + path.string() + "`");
    }

    Unread unread;
    // A section that is missing has none of its keys
    const auto section = [&config, &unread](const char* name) {
        return Reader(config.value(name, json::object()), full_name("Config", name), unread);
    };
    keys(io, section("IO"));
    keys(sim, section("Simulation"));
    keys(graphics, section("Graphics"));
    body_data = read_bodies(config, unread);
    // Relative universe paths are relative to the config file, not the working directory
    io.universe_infile = path.parent_path() / io.universe_infile;
    io.universe_outfile = path.parent_path() / io.universe_outfile;

    // The run's realism options, validated with the rest
    const bool realism_ok = sim.realism.override_with(realism);
    const bool io_ok = check(io, unread);
    const bool sim_ok = check(sim, unread);
    const bool graphics_ok = check(graphics, unread);
    const bool body_data_ok = check_bodies(body_data, unread);
    if (unread.empty()) {  // or it may warn about what just couldn't be read
        warn_about_idle_realism();
    }
    constexpr auto symbol = [](bool ok) { return ok ? "✅" : "❌"; };
    Log::info("IO Configuration: {}", symbol(io_ok));
    Log::info("Simulation Configuration: {}", symbol(sim_ok));
    Log::info("Graphics Configuration: {}", symbol(graphics_ok));
    Log::info("Bodies Configuration: {}", symbol(body_data_ok));
    if (!unread.empty()) {
        throw std::runtime_error("Failed to parse config: `" + path.string() + "`");
    }
    if (!(realism_ok && io_ok && sim_ok && graphics_ok && body_data_ok)) {
        throw std::runtime_error("Failed to validate config: `" + path.string() + "`");
    }

    if (!realism.empty()) {
        const uint32_t interval = sim.realism.extra_force_interval;
        Log::info("Realism options of the run instead of the config's: {}, extra forces every {}",
                sim.realism.options_on(),
                interval == 1 ? "step" : fmt::format("{} steps", interval));
    }
    if (io.echo_config) {
        print();
    }
    Log::debug("Parsed configuration from `{}`: [{}]", path.c_str(), sw);
}

void Config::print() {
    fmt::println("Configuration:{}{}{}{}", io.to_string(), sim.to_string(), graphics.to_string(),
            bodies_to_string(body_data));
}

static std::string section_to_string(const char* name, auto section) {
    Printer key(name);
    keys(section, key);
    return key.text;
}

std::string Config::IO::to_string() const {
    return section_to_string("IO", *this);
}

std::string Config::Simulation::to_string() const {
    return section_to_string("Simulation", *this);
}

std::string Config::Graphics::to_string() const {
    return section_to_string("Graphics", *this);
}

bool Config::IO::validate() {
    return check(*this, {});
}

bool Config::Simulation::validate() {
    return check(*this, {});
}

bool Config::Graphics::validate() {
    return check(*this, {});
}

std::string_view Config::Simulation::simtype_to_string(SimType simtype) {
    return name_of(simtype, SIMTYPES);
}

bool Config::Simulation::parse_simtype() {
    return parse_name(simtype_str, simtype, SIMTYPES);
}

std::string_view Config::Graphics::Camera::projection_to_string(Projection projection) {
    return name_of(projection, PROJECTIONS);
}

bool Config::Graphics::Camera::parse_projection() {
    return parse_name(projection_str, projection, PROJECTIONS);
}

std::string_view Config::Graphics::trails_frame_to_string(TrailsFrame trails_frame) {
    return name_of(trails_frame, TRAILS_FRAMES);
}

bool Config::Graphics::parse_trails_frame() {
    return parse_name(trails_frame_str, trails_frame, TRAILS_FRAMES);
}

std::string_view Config::Graphics::color_mode_to_string(ColorMode color_mode) {
    return name_of(color_mode, COLOR_MODES);
}

bool Config::Graphics::parse_color_mode() {
    return parse_name(color_mode_str, color_mode, COLOR_MODES);
}
