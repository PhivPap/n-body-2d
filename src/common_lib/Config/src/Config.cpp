#include "Config/Config.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <ranges>
#include <set>
#include <system_error>

#include "Body/Body.hpp"
#include "Constants/Constants.hpp"
#include "Logger/Logger.hpp"
#include "StopWatch/StopWatch.hpp"
#include "fmt/base.h"
#include "fmt/color.h"
#include "nlohmann/json.hpp"

using json = nlohmann::json;


// The Bodies section: an object (it throws otherwise) of objects with any of "radius_m",
// "spin_rate_rad_s", "moment_of_inertia", "love_number", "time_lag_s" and "albedo" (numbers),
// "relativistic"
// (a boolean), "zonal" (an array of numbers), "tesseral" (an array of arrays of [C, S] pairs),
// "pole" and "prime_meridian" (arrays of 3 numbers)
static std::map<std::string, Config::BodyData> parse_body_data(const json& j_bodies) {
    std::map<std::string, Config::BodyData> body_data;
    for (const auto& [id, j_body] : j_bodies.get<std::map<std::string, json>>()) {
        if (!j_body.is_object()) {
            throw std::runtime_error("Bodies `" + id + "` is not an object");
        }
        const auto number = [&j_body](const char* key) -> std::optional<double> {
            return j_body.contains(key) ? std::optional(j_body.at(key).get<double>())
                                        : std::nullopt;
        };
        const auto direction = [&j_body, &id](const char* key)
                -> std::optional<sf::Vector3<double>> {
            if (!j_body.contains(key)) {
                return std::nullopt;
            }
            const json& j_vector = j_body.at(key);
            if (!j_vector.is_array() || j_vector.size() != 3) {
                throw std::runtime_error("Bodies `" + id + "`: " + key + " is not [x, y, z]");
            }
            return sf::Vector3<double>(j_vector.at(0), j_vector.at(1), j_vector.at(2));
        };
        std::vector<std::vector<std::array<double, 2>>> tesseral;
        for (const json& j_degree : j_body.value("tesseral", json::array())) {
            std::vector<std::array<double, 2>>& orders = tesseral.emplace_back();
            for (const json& j_pair : j_degree) {
                if (!j_pair.is_array() || j_pair.size() != 2) {
                    throw std::runtime_error("Bodies `" + id + "`: tesseral has a coefficient "
                                             "that is not a [C, S] pair");
                }
                orders.push_back({j_pair.at(0), j_pair.at(1)});
            }
        }
        body_data.emplace(id, Config::BodyData{.radius_m = number("radius_m"),
                .relativistic = j_body.value("relativistic", false),
                .zonal = j_body.value("zonal", std::vector<double>()),
                .tesseral = std::move(tesseral),
                .pole = direction("pole"),
                .prime_meridian = direction("prime_meridian"),
                .spin_rate_rad_s = number("spin_rate_rad_s"),
                .moment_of_inertia = number("moment_of_inertia"),
                .love_number = number("love_number"),
                .time_lag_s = number("time_lag_s"),
                .albedo = number("albedo")});
    }
    return body_data;
}

Config::Config(const fs::path& path) : Config(path, RealismOverrides{}) {}

Config::Config(const fs::path& path, const RealismOverrides& realism) {
    const StopWatch sw;
    bool echo_config = false;
    try {
        const json json_cfg = json::parse(std::ifstream(path.c_str()));

        const auto j_io = json_cfg.at("IO");
        echo_config = j_io.at("echo_config");
        // Relative universe paths are relative to the config file, not the working directory
        const fs::path config_dir = path.parent_path();
        io = IO{.universe_infile = config_dir / fs::path(j_io.at("universe_infile")),
                .universe_outfile = config_dir / fs::path(j_io.at("universe_outfile")),
                .echo_bodies = j_io.at("echo_bodies")};

        const auto j_sim = json_cfg.at("Simulation");
        const auto optional_number = [&j_sim](const char* key) -> std::optional<double> {
            return j_sim.contains(key) ? std::optional(j_sim.at(key).get<double>()) : std::nullopt;
        };
        const auto j_realism = j_sim.at("realism");
        sim = Simulation{.timestep = j_sim.at("timestep"),
                .iterations = j_sim.at("iterations"),
                .simtype_str = j_sim.at("algorithm"),
                .theta = j_sim.at("theta"),
                .softening_factor = optional_number("softening_factor"),
                .softening_length_m = optional_number("softening_length_m"),
                .threads = j_sim.at("threads"),
                .realism = {.relativity = j_realism.at("relativity"),
                        .all_pairs_relativity = j_realism.at("all_pairs_relativity"),
                        .oblateness = j_realism.at("oblateness"),
                        .precessing_poles = j_realism.at("precessing_poles"),
                        .tesseral = j_realism.at("tesseral"),
                        .tides = j_realism.at("tides"),
                        .fourth_order = j_realism.at("fourth_order"),
                        .extra_force_interval = j_realism.at("extra_force_interval")}};

        const auto j_graphics = json_cfg.at("Graphics");
        const auto j_camera = j_graphics.at("camera");
        const auto j_target = j_camera.at("target_m");
        const auto j_selection = j_graphics.at("selection");
        const auto j_named_bodies = j_graphics.at("named_bodies");
        const auto j_render = j_graphics.at("render");
        std::map<std::string, Graphics::GroupStyle> group_styles;
        // An object (it throws otherwise) of {"color": "#rrggbb", "brightness": number}, with
        // "radius_m" and "albedo" (numbers) if given
        for (const auto& [key, j_style] :
                j_render.at("groups").get<std::map<std::string, json>>()) {
            const auto number = [&j_style](const char* field) -> std::optional<double> {
                return j_style.contains(field) ? std::optional(j_style.at(field).get<double>())
                                               : std::nullopt;
            };
            group_styles.emplace(key, Graphics::GroupStyle{.color_str = j_style.at("color"),
                    .brightness = j_style.at("brightness"), .radius_m = number("radius_m"),
                    .albedo = number("albedo")});
        }
        graphics = Graphics{.enabled = j_graphics.at("enabled"),
                .resolution = {j_graphics.at("resolution").at(0),
                        j_graphics.at("resolution").at(1)},
                .vsync_enabled = j_graphics.at("vsync"),
                .fps = j_graphics.at("fps"),
                .camera = {.projection_str = j_camera.at("projection"),
                        .target_m = {j_target.at(0), j_target.at(1), j_target.at(2)},
                        .distance_m = j_camera.at("distance_m"),
                        .yaw_deg = j_camera.at("yaw_deg"),
                        .pitch_deg = j_camera.at("pitch_deg"),
                        .fov_deg = j_camera.at("fov_deg")},
                .show_grid = j_graphics.at("show_grid"),
                .panel_update_hz = j_graphics.at("panel_update_hz"),
                .show_commands_panel = j_graphics.at("show_commands_panel"),
                .show_config_panel = j_graphics.at("show_config_panel"),
                .show_stats_panel = j_graphics.at("show_stats_panel"),
                .show_action_log_panel = j_graphics.at("show_action_log_panel"),
                .show_inspector_panel = j_graphics.at("show_inspector_panel"),
                .show_legend_panel = j_graphics.at("show_legend_panel"),
                .selection_show = j_selection.at("show"),
                .selection_show_center_of_mass = j_selection.at("show_center_of_mass"),
                .follow_selected = j_selection.at("follow"),
                .selection_show_orbit = j_selection.at("show_orbit"),
                .named_bodies_show_labels = j_named_bodies.at("show_labels"),
                .named_bodies_scale_by_mass = j_named_bodies.at("scale_by_mass"),
                .trails_fade = std::chrono::duration<double>(j_graphics.at("trails_fade_time_s")
                        .get<double>()),
                .trails_frame_str = j_graphics.at("trails_frame"),
                .color_mode_str = j_render.at("color_mode"),
                .exposure_ev = j_render.at("exposure_ev"),
                .bloom = j_render.at("bloom"),
                .reference_radius_m = j_render.at("reference_radius_m"),
                .group_styles = std::move(group_styles)};

        body_data = parse_body_data(json_cfg.at("Bodies"));
    }
    catch (const std::exception& e) {
        Log::error("{}", e.what());
        throw std::runtime_error("Failed to parse config: `" + path.string() + "`");
    }

    // The run's realism options, validated with the rest
    const bool realism_ok = sim.realism.override_with(realism);
    if (!validate() || !realism_ok) {
        throw std::runtime_error("Failed to validate config: `" + path.string() + "`");
    }
    if (!realism.empty()) {
        const uint32_t interval = sim.realism.extra_force_interval;
        Log::info("Realism options of the run instead of the config's: {}, extra forces every {}",
                sim.realism.options_on(),
                interval == 1 ? "step" : fmt::format("{} steps", interval));
    }

    if (echo_config) {
        print();
    }

    Log::debug("Parsed configuration from `{}`: [{}]", path.c_str(), sw);
}

// The Bodies section's entries, by what they hold
static std::string body_data_to_string(const std::map<std::string, Config::BodyData>& body_data) {
    constexpr const char* fmt_str = R"(
  Bodies:
    entries:             {}
    with a radius:       {}
    relativistic:        {}
    oblate:              {}
    with tesseral terms: {}
    with a spin:         {}
    tidal:               {}
    with an albedo:      {})";
    const auto count = [&body_data](const auto& has) {
        return std::count_if(body_data.begin(), body_data.end(),
                [&has](const auto& entry) { return has(entry.second); });
    };
    return fmt::format(fmt_str, body_data.size(),
            count([](const Config::BodyData& data) { return data.radius_m.has_value(); }),
            count([](const Config::BodyData& data) { return data.relativistic; }),
            count([](const Config::BodyData& data) { return !data.zonal.empty(); }),
            count([](const Config::BodyData& data) { return !data.tesseral.empty(); }),
            count([](const Config::BodyData& data) { return data.moment_of_inertia.has_value(); }),
            count([](const Config::BodyData& data) { return data.love_number.has_value(); }),
            count([](const Config::BodyData& data) { return data.albedo.has_value(); }));
}

void Config::print() {
    fmt::println("Configuration:{}{}{}{}", io.to_string(), sim.to_string(), graphics.to_string(),
            body_data_to_string(body_data));
}

std::map<std::string, Config::BodyData> Config::read_body_data(const fs::path& path) {
    std::map<std::string, BodyData> body_data;
    try {
        body_data = parse_body_data(json::parse(std::ifstream(path.c_str())).at("Bodies"));
    }
    catch (const std::exception& e) {
        Log::error("{}", e.what());
        throw std::runtime_error("Failed to parse the Bodies section of `" + path.string() + "`");
    }
    bool ok = true;
    for (auto& [id, data] : body_data) {
        ok &= data.validate(id);
    }
    if (!ok) {
        throw std::runtime_error("Failed to validate the Bodies section of `" + path.string()
                                 + "`");
    }
    return body_data;
}

// Numbers are written in the shortest form that reads back exactly (nlohmann's), and only the
// fields that an entry has
void Config::write_body_data(const fs::path& path,
        const std::map<std::string, BodyData>& body_data) {
    const auto vector = [](const sf::Vector3<double>& v) { return json::array({v.x, v.y, v.z}); };
    json j_bodies = json::object();
    for (const auto& [id, data] : body_data) {
        json j_body = json::object();
        if (data.radius_m) {
            j_body["radius_m"] = *data.radius_m;
        }
        if (data.relativistic) {
            j_body["relativistic"] = true;
        }
        if (!data.zonal.empty()) {
            j_body["zonal"] = data.zonal;
        }
        if (!data.tesseral.empty()) {
            j_body["tesseral"] = data.tesseral;
        }
        if (data.pole) {
            j_body["pole"] = vector(*data.pole);
        }
        if (data.prime_meridian) {
            j_body["prime_meridian"] = vector(*data.prime_meridian);
        }
        for (const auto& [key, value] : {std::pair{"spin_rate_rad_s", data.spin_rate_rad_s},
                     {"moment_of_inertia", data.moment_of_inertia},
                     {"love_number", data.love_number}, {"time_lag_s", data.time_lag_s},
                     {"albedo", data.albedo}}) {
            if (value) {
                j_body[key] = *value;
            }
        }
        j_bodies[id] = std::move(j_body);
    }
    std::ofstream file(path);
    file << j_bodies.dump(4) << '\n';
    file.close();  // a failure to write what was buffered shows then
    if (!file) {
        throw std::runtime_error("Failed to write the bodies' data to `" + path.string() + "`");
    }
}

std::vector<Config::IndexedBodyData> Config::index_body_data(
        const std::map<std::string, BodyData>& body_data, const Bodies& bodies) {
    std::vector<IndexedBodyData> indexed;
    if (body_data.empty()) {
        return indexed;
    }
    std::set<std::string_view> matched;
    for (uint64_t i = 0; i < bodies.n; i++) {
        if (const auto it = body_data.find(bodies.id(i)); it != body_data.end()) {
            indexed.push_back({.index = i, .data = it->second});
            matched.insert(it->first);
        }
    }
    std::string unmatched;
    for (const auto& [id, data] : body_data) {
        if (!matched.contains(id)) {
            unmatched += fmt::format("{}`{}`", unmatched.empty() ? "" : ", ", id);
        }
    }
    if (!unmatched.empty()) {
        Log::warning("Config::Bodies: no body has the id {}", unmatched);
    }
    return indexed;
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

bool Config::validate() {
    constexpr auto symbol = [](bool ok) constexpr { return ok ? "✅" : "❌"; };

    const bool io_cfg_ok = io.validate();
    const bool sim_cfg_ok = sim.validate();
    const bool graphics_cfg_ok = graphics.validate();
    bool body_data_ok = true;
    for (auto& [id, data] : body_data) {
        body_data_ok &= data.validate(id);
    }
    warn_about_idle_realism();

    Log::info("IO Configuration: {}", symbol(io_cfg_ok));
    Log::info("Simulation Configuration: {}", symbol(sim_cfg_ok));
    Log::info("Graphics Configuration: {}", symbol(graphics_cfg_ok));
    Log::info("Bodies Configuration: {}", symbol(body_data_ok));

    return io_cfg_ok && sim_cfg_ok && graphics_cfg_ok && body_data_ok;
}

// Realism options that the Bodies section gives nothing to do change nothing, which is allowed (a
// config may turn them on for any universe) but probably not meant
void Config::warn_about_idle_realism() const {
    const Simulation::Realism& realism = sim.realism;
    const auto any = [this](const auto& has) {
        return std::any_of(body_data.begin(), body_data.end(),
                [&has](const auto& entry) { return has(entry.second); });
    };
    const bool relativistic = any([](const BodyData& data) { return data.relativistic; });
    const bool oblate = any([](const BodyData& data) {
        return std::any_of(data.zonal.begin(), data.zonal.end(), [](double j) { return j != 0.0; });
    });
    const bool tesseral = any([](const BodyData& data) {
        return std::ranges::any_of(data.tesseral | std::views::join,
                [](const std::array<double, 2>& cs) { return cs[0] != 0.0 || cs[1] != 0.0; });
    });
    const bool tidal = any([](const BodyData& data) { return data.love_number > 0.0; });
    const bool spinning =
            any([](const BodyData& data) { return data.moment_of_inertia.has_value(); });
    // Between all pairs, every body is relativistic
    const bool all_pairs = realism.relativity && realism.all_pairs_relativity;
    if (realism.relativity && !relativistic && !all_pairs) {
        Log::warning("Config::Simulation::realism::relativity is on, but no body is relativistic");
    }
    if (realism.all_pairs_relativity && !realism.relativity) {
        Log::warning("Config::Simulation::realism::all_pairs_relativity is on, but relativity is "
                     "off");
    }
    if (realism.oblateness && !oblate) {
        Log::warning("Config::Simulation::realism::oblateness is on, but no body is oblate");
    }
    if (realism.precessing_poles && !realism.oblateness) {
        Log::warning("Config::Simulation::realism::precessing_poles is on, but oblateness is off");
    }
    if (realism.precessing_poles && !spinning) {
        Log::warning("Config::Simulation::realism::precessing_poles is on, but no body has a "
                     "moment of inertia");
    }
    if (realism.tesseral && !tesseral) {
        Log::warning("Config::Simulation::realism::tesseral is on, but no body has tesseral "
                     "harmonics");
    }
    if (realism.tides && !tidal) {
        Log::warning("Config::Simulation::realism::tides is on, but no body has a Love number");
    }
    if (realism.extra_force_interval > 1 && !(realism.relativity && relativistic) && !all_pairs
            && !(realism.oblateness && oblate) && !(realism.tesseral && tesseral)
            && !(realism.tides && tidal)) {
        Log::warning("Config::Simulation::realism::extra_force_interval is {}, but no extra force "
                     "acts", realism.extra_force_interval);
    }
}

// `v` scaled to its largest component first, so that its length neither overflows nor underflows,
// then to 1, or nothing if it has no direction (or a component that isn't finite, which std::max
// may pass over)
static std::optional<sf::Vector3<double>> unit_vector(const sf::Vector3<double>& v) {
    const double largest = std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)});
    if (!(std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && largest > 0.0)) {
        return std::nullopt;
    }
    const sf::Vector3<double> scaled = v / largest;
    return scaled / scaled.length();
}

bool Config::BodyData::validate(const std::string& id) {
    using namespace Constants::Simulation;
    bool ok = true;
    const auto check = [&ok, &id](bool valid, std::string_view message) {
        if (!valid) {
            ok = false;
            Log::error("Config::Bodies `{}`: {}", id, message);
        }
    };
    const auto non_negative = [](const std::optional<double>& x) {
        return !x || (std::isfinite(*x) && *x >= 0.0);
    };
    if (radius_m && !(std::isfinite(*radius_m) && *radius_m > 0.0)) {
        ok = false;
        Log::error("Config::Bodies `{}`: radius_m {} must be > 0", id, *radius_m);
    }
    if (zonal.size() > ZONAL_DEGREE_MAX - 1) {
        ok = false;
        Log::error("Config::Bodies `{}`: zonal has {} coefficients, more than J2 to J{}", id,
                zonal.size(), ZONAL_DEGREE_MAX);
    }
    for (size_t k = 0; k < zonal.size(); k++) {
        if (!(std::abs(zonal[k]) < HARMONIC_COEFFICIENT_MAX)) {
            ok = false;
            Log::error("Config::Bodies `{}`: zonal J{} = {} must be below {} in magnitude", id,
                    k + 2, zonal[k], HARMONIC_COEFFICIENT_MAX);
        }
    }
    check(zonal.empty() || (radius_m && pole), "zonal needs radius_m and pole");
    if (tesseral.size() > TESSERAL_DEGREE_MAX - 1) {
        ok = false;
        Log::error("Config::Bodies `{}`: tesseral has {} degrees, more than 2 to {}", id,
                tesseral.size(), TESSERAL_DEGREE_MAX);
    }
    for (size_t k = 0; k < tesseral.size(); k++) {
        const size_t degree = k + 2;
        if (tesseral[k].size() != degree) {
            ok = false;
            Log::error("Config::Bodies `{}`: tesseral degree {} has {} orders, not {}", id, degree,
                    tesseral[k].size(), degree);
        }
        for (size_t order = 1; order <= tesseral[k].size(); order++) {
            const auto [c, s] = tesseral[k][order - 1];
            if (!(std::abs(c) < HARMONIC_COEFFICIENT_MAX
                        && std::abs(s) < HARMONIC_COEFFICIENT_MAX)) {
                ok = false;
                Log::error("Config::Bodies `{}`: tesseral C{}{} = {}, S{}{} = {} must be below {} "
                           "in magnitude", id, degree, order, c, degree, order, s,
                        HARMONIC_COEFFICIENT_MAX);
            }
        }
    }
    check(tesseral.empty() || (radius_m && pole && prime_meridian && spin_rate_rad_s),
            "tesseral needs radius_m, pole, prime_meridian and spin_rate_rad_s");
    if (pole) {
        if (const auto unit = unit_vector(*pole)) {
            *pole = *unit;
        }
        else {
            ok = false;
            Log::error("Config::Bodies `{}`: pole ({}, {}, {}) is not a direction", id, pole->x,
                    pole->y, pole->z);
        }
    }
    if (prime_meridian) {
        // Made normal to the pole: what of it lies along the pole is a generated config's rounding
        const auto unit = unit_vector(*prime_meridian);
        const sf::Vector3<double> equatorial =
                unit && pole ? *unit - unit->dot(*pole) * *pole : sf::Vector3<double>();
        if (equatorial.length() > PRIME_MERIDIAN_MIN_SINE) {
            *prime_meridian = equatorial / equatorial.length();
        }
        else {
            ok = false;
            Log::error("Config::Bodies `{}`: prime_meridian ({}, {}, {}) needs a pole, and a "
                       "direction away from it", id, prime_meridian->x, prime_meridian->y,
                    prime_meridian->z);
        }
    }
    check(non_negative(spin_rate_rad_s), "spin_rate_rad_s must be >= 0");
    check(!spin_rate_rad_s || pole, "spin_rate_rad_s needs pole");
    if (moment_of_inertia
            && !(*moment_of_inertia > 0.0 && *moment_of_inertia <= MOMENT_OF_INERTIA_MAX)) {
        ok = false;
        Log::error("Config::Bodies `{}`: moment_of_inertia {} must be > 0 and <= {}", id,
                *moment_of_inertia, MOMENT_OF_INERTIA_MAX);
    }
    check(!moment_of_inertia || (radius_m && spin_rate_rad_s > 0.0),
            "moment_of_inertia needs radius_m and a spin_rate_rad_s above 0");
    if (love_number && !(*love_number >= 0.0 && *love_number <= LOVE_NUMBER_MAX)) {
        ok = false;
        Log::error("Config::Bodies `{}`: love_number {} must be >= 0 and <= {}", id, *love_number,
                LOVE_NUMBER_MAX);
    }
    check(!love_number || radius_m, "love_number needs radius_m");
    check(non_negative(time_lag_s), "time_lag_s must be >= 0");
    check(!time_lag_s || love_number, "time_lag_s needs love_number");
    if (albedo && !(*albedo >= 0.0 && *albedo <= ALBEDO_MAX)) {
        ok = false;
        Log::error("Config::Bodies `{}`: albedo {} must be >= 0 and <= {}", id, *albedo,
                ALBEDO_MAX);
    }
    return ok;
}

static std::string to_lower(std::string_view sv) {
    std::string s;
    s.reserve(sv.size());
    for (char c : sv) {
        s += std::tolower(static_cast<unsigned char>(c));
    }
    return s;
}

// "#rrggbb", in either letter case
static std::optional<sf::Color> parse_hex_color(std::string_view str) {
    uint32_t rgb = 0;
    if (str.size() != 7 || str[0] != '#') {
        return std::nullopt;
    }
    const char* end = str.data() + str.size();
    if (const auto [ptr, ec] = std::from_chars(str.data() + 1, end, rgb, 16);
            ec != std::errc() || ptr != end) {
        return std::nullopt;
    }
    return sf::Color(static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8),
            static_cast<uint8_t>(rgb));
}

template <typename T>
bool in_range(const T& value, const std::pair<T, T>& range) {
    return value >= range.first && value <= range.second;
};

template <typename T>
struct fmt::formatter<Range<T>> {
    constexpr auto parse(format_parse_context& ctx) {
        return ctx.begin();
    }
    template <typename FormatContext>
    auto format(const Range<T>& r, FormatContext& ctx) const -> decltype(ctx.out()) {
        return fmt::format_to(ctx.out(), "[{}, {}]", r.first, r.second);
    }
};

std::string Config::IO::to_string() const {
    constexpr const char* fmt_str = R"(
  IO:
    universe_infile:     `{}`
    universe_outfile:    `{}`
    echo_bodies:         {})";
    return fmt::format(fmt_str, universe_infile.string(), universe_outfile.string(), echo_bodies);
}

bool Config::IO::validate() {
    bool ok = true;
    try {
        universe_infile = resolve_infile_path(universe_infile);
    }
    catch (const std::exception& e) {
        ok = false;
        Log::error("Config::IO::universe_infile: {}", e.what());
    }
    try {
        universe_outfile = resolve_outfile_path(universe_outfile);
    }
    catch (const std::exception& e) {
        ok = false;
        Log::error("Config::IO::universe_outfile: {}", e.what());
    }
    return ok;
}

std::string_view Config::Simulation::simtype_to_string(SimType simtype) {
    switch (simtype) {
    case SimType::BARNES_HUT:
        return "Barnes-Hut";
    case SimType::ALL_PAIRS:
        return "All Pairs";
    case SimType::BARNES_HUT_GPU:
        return "Barnes-Hut GPU";
    }
    assert(false);
    return {};
}

bool Config::Simulation::parse_simtype() {
    const auto simtype_str_lower = to_lower(simtype_str);

    bool ok = true;
    if (simtype_str_lower == to_lower(simtype_to_string(SimType::ALL_PAIRS))) {
        simtype = SimType::ALL_PAIRS;
    }
    else if (simtype_str_lower == to_lower(simtype_to_string(SimType::BARNES_HUT))) {
        simtype = SimType::BARNES_HUT;
    }
    else if (simtype_str_lower == to_lower(simtype_to_string(SimType::BARNES_HUT_GPU))) {
        simtype = SimType::BARNES_HUT_GPU;
    }
    else {
        ok = false;
    }

    if (ok) {
        simtype_str = simtype_to_string(simtype);
    }

    return ok;
}

const std::array<Config::Simulation::Realism::Option, 7> Config::Simulation::Realism::OPTIONS{{
        {.name = "relativity", .on = &Realism::relativity, .needs = "", .extra_force = true},
        {.name = "all_pairs_relativity", .on = &Realism::all_pairs_relativity,
                .needs = "relativity", .extra_force = true},
        {.name = "oblateness", .on = &Realism::oblateness, .needs = "", .extra_force = true},
        {.name = "precessing_poles", .on = &Realism::precessing_poles, .needs = "oblateness",
                .extra_force = true},
        {.name = "tesseral", .on = &Realism::tesseral, .needs = "", .extra_force = true},
        {.name = "tides", .on = &Realism::tides, .needs = "", .extra_force = true},
        {.name = "fourth_order", .on = &Realism::fourth_order, .needs = "",
                .extra_force = false}}};

const Config::Simulation::Realism::Option* Config::Simulation::Realism::option(
        std::string_view name) {
    const auto it = std::ranges::find(OPTIONS, name, &Option::name);
    return it != OPTIONS.end() ? &*it : nullptr;
}

bool Config::Simulation::Realism::acts(const Option& option) const {
    const Option* needed = this->option(option.needs);
    return this->*option.on && (option.needs.empty() || (needed && acts(*needed)));
}

bool Config::Simulation::Realism::override_with(const RealismOverrides& overrides) {
    bool ok = true;
    for (const auto& [name, on] : overrides.options) {
        if (const Option* found = option(name)) {
            this->*found->on = on;
            continue;
        }
        ok = false;
        std::string options;
        for (const Option& known : OPTIONS) {
            options += fmt::format("{}`{}`", options.empty() ? "" : ", ", known.name);
        }
        Log::error("Config::Simulation::realism: `{}` is not one of the realism options {}", name,
                options);
    }
    if (overrides.extra_force_interval) {
        extra_force_interval = *overrides.extra_force_interval;
    }
    return ok;
}

std::string Config::Simulation::Realism::options_on() const {
    std::string on;
    for (const Option& option : OPTIONS) {
        if (this->*option.on) {
            on += fmt::format("{}{}", on.empty() ? "" : ", ", option.name);
        }
    }
    return on.empty() ? "none" : on;
}

std::map<std::string, bool> Config::RealismOverrides::options_from_list(std::string_view list) {
    std::map<std::string, bool> options;
    for (const Simulation::Realism::Option& option : Simulation::Realism::OPTIONS) {
        options.emplace(option.name, false);
    }
    if (list == "none") {
        return options;
    }
    for (const auto part : std::views::split(list, ',')) {
        std::string_view name(part.begin(), part.end());
        name.remove_prefix(std::min(name.find_first_not_of(' '), name.size()));
        name.remove_suffix(name.size() - std::min(name.find_last_not_of(' ') + 1, name.size()));
        if (!name.empty()) {
            options[std::string(name)] = true;
        }
    }
    return options;
}

bool Config::RealismOverrides::empty() const {
    return options.empty() && !extra_force_interval;
}

std::string Config::Simulation::to_string() const {
    constexpr const char* fmt_str = R"(
  Simulation:
    timestep:            {}
    iterations:          {}
    algorithm:           `{}`
    theta:               {}
    softening_factor:    {}
    softening_length_m:  {}
    threads:             {}
    relativity:          {}
    all_pairs_relativity {}
    oblateness:          {}
    precessing_poles:    {}
    tesseral:            {}
    tides:               {}
    fourth_order:        {}
    extra_force_interval {})";
    const auto optional_str = [](const std::optional<double>& x) {
        return x ? fmt::format("{}", *x) : "-";
    };
    return fmt::format(fmt_str, timestep, iterations, simtype_str, theta,
            optional_str(softening_factor), optional_str(softening_length_m), threads,
            realism.relativity, realism.all_pairs_relativity, realism.oblateness,
            realism.precessing_poles, realism.tesseral, realism.tides, realism.fourth_order,
            realism.extra_force_interval);
}

bool Config::Simulation::validate() {
    using namespace Constants::Simulation;
    bool ok = true;
    if (!in_range(timestep, TIMESTEP_RANGE)) {
        ok = false;
        Log::error("Config::Simulation::timestep {} not within allowed range {}", timestep,
                TIMESTEP_RANGE);
    }
    if (!parse_simtype()) {
        ok = false;
        Log::error("Config::Simulation::algorithm `{}` is not one of `{}`, `{}`, `{}`", simtype_str,
                simtype_to_string(SimType::ALL_PAIRS), simtype_to_string(SimType::BARNES_HUT),
                simtype_to_string(SimType::BARNES_HUT_GPU));
    }
#ifndef NBODY_CUDA
    else if (simtype == SimType::BARNES_HUT_GPU) {
        ok = false;
        Log::error("Config::Simulation::algorithm `{}` needs a build with CUDA", simtype_str);
    }
#endif
    if (!in_range(theta, THETA_RANGE)) {
        ok = false;
        Log::error("Config::Simulation::theta {} not within allowed range {}", theta, THETA_RANGE);
    }
    if (softening_factor.has_value() == softening_length_m.has_value()) {
        ok = false;
        Log::error(
                "Config::Simulation needs exactly one of softening_factor and softening_length_m");
    }
    if (softening_factor && !in_range(*softening_factor, SOFTENING_FACTOR_RANGE)) {
        ok = false;
        Log::error("Config::Simulation::softening_factor {} not within allowed range {}",
                *softening_factor, SOFTENING_FACTOR_RANGE);
    }
    if (softening_length_m && !(std::isfinite(*softening_length_m) && *softening_length_m >= 0)) {
        ok = false;
        Log::error("Config::Simulation::softening_length_m {} must be >= 0", *softening_length_m);
    }
    if (!in_range(threads, THREADS_RANGE)) {
        ok = false;
        Log::error("Config::Simulation::threads {} not within allowed range {}", threads,
                THREADS_RANGE);
    }
    if (!in_range(realism.extra_force_interval, EXTRA_FORCE_INTERVAL_RANGE)) {
        ok = false;
        Log::error("Config::Simulation::realism::extra_force_interval {} not within allowed range "
                   "{}", realism.extra_force_interval, EXTRA_FORCE_INTERVAL_RANGE);
    }
    // The trees evaluate the extra forces by slices of the bodies, and the pass between all pairs
    // takes them all
    if (realism.all_pairs_relativity && simtype != SimType::ALL_PAIRS) {
        ok = false;
        Log::error("Config::Simulation::realism::all_pairs_relativity needs the `{}` algorithm, "
                   "not `{}`", simtype_to_string(SimType::ALL_PAIRS), simtype_str);
    }
    // The bodies' turning frames and spins live on the host, and the GPU's pass leaves out the
    // tides (ExtraForces::pull())
    for (const auto& [name, on] : {std::pair{"precessing_poles", realism.precessing_poles},
                 {"tesseral", realism.tesseral}, {"tides", realism.tides}}) {
        if (on && simtype == SimType::BARNES_HUT_GPU) {
            ok = false;
            Log::error("Config::Simulation::realism::{} needs the `{}` or `{}` algorithm, not `{}`",
                    name, simtype_to_string(SimType::ALL_PAIRS),
                    simtype_to_string(SimType::BARNES_HUT), simtype_str);
        }
    }
    return ok;
}

std::string Config::Graphics::to_string() const {
    constexpr const char* fmt_str = R"(
  Graphics:
    enabled:             {}
    resolution:          {}x{}
    vsync_enabled:       {}
    fps:                 {}
    projection:          `{}`
    target_m:            ({}, {}, {})
    distance_m:          {}
    yaw_deg:             {}
    pitch_deg:           {}
    fov_deg:             {}
    show_grid:           {}
    show_commands_panel: {}
    show_config_panel:   {}
    show_stats_panel:    {}
    show_action_log:     {}
    show_inspector:      {}
    show_legend:         {}
    panel_update_hz      {}
    selection_show:      {}
    selection_show_CoM:  {}
    follow_selected:     {}
    selection_orbit:     {}
    show_labels:         {}
    scale_by_mass:       {}
    trails_fade_time_s:  {}
    trails_frame:        `{}`
    color_mode:          `{}`
    exposure_ev:         {}
    bloom:               {}
    reference_radius_m:  {}
    group_styles:        {})";
    return fmt::format(fmt_str, enabled, resolution.x, resolution.y, vsync_enabled, fps,
            camera.projection_str, camera.target_m.x, camera.target_m.y, camera.target_m.z,
            camera.distance_m, camera.yaw_deg, camera.pitch_deg, camera.fov_deg, show_grid,
            show_commands_panel, show_config_panel, show_stats_panel,
            show_action_log_panel, show_inspector_panel, show_legend_panel, panel_update_hz,
            selection_show, selection_show_center_of_mass, follow_selected, selection_show_orbit,
            named_bodies_show_labels, named_bodies_scale_by_mass, trails_fade.count(),
            trails_frame_str, color_mode_str, exposure_ev, bloom, reference_radius_m,
            group_styles.size());
}

std::string_view Config::Graphics::trails_frame_to_string(TrailsFrame trails_frame) {
    switch (trails_frame) {
    case TrailsFrame::WORLD:
        return "World";
    case TrailsFrame::FOLLOWED:
        return "Followed";
    }
    assert(false);
    return {};
}

bool Config::Graphics::parse_trails_frame() {
    const auto trails_frame_str_lower = to_lower(trails_frame_str);
    for (const TrailsFrame frame : {TrailsFrame::WORLD, TrailsFrame::FOLLOWED}) {
        if (trails_frame_str_lower == to_lower(trails_frame_to_string(frame))) {
            trails_frame = frame;
            trails_frame_str = trails_frame_to_string(frame);
            return true;
        }
    }
    return false;
}

std::string_view Config::Graphics::color_mode_to_string(ColorMode color_mode) {
    switch (color_mode) {
    case ColorMode::WHITE:
        return "White";
    case ColorMode::GROUPS:
        return "Groups";
    case ColorMode::SPEED:
        return "Speed";
    case ColorMode::DOPPLER:
        return "Doppler";
    case ColorMode::DENSITY:
        return "Density";
    }
    assert(false);
    return {};
}

bool Config::Graphics::parse_color_mode() {
    const auto color_mode_str_lower = to_lower(color_mode_str);
    for (const ColorMode mode : {ColorMode::WHITE, ColorMode::GROUPS, ColorMode::SPEED,
                 ColorMode::DOPPLER, ColorMode::DENSITY}) {
        if (color_mode_str_lower == to_lower(color_mode_to_string(mode))) {
            color_mode = mode;
            color_mode_str = color_mode_to_string(mode);
            return true;
        }
    }
    return false;
}

std::string_view Config::Graphics::Camera::projection_to_string(Projection projection) {
    switch (projection) {
    case Projection::PERSPECTIVE:
        return "Perspective";
    case Projection::ORTHOGRAPHIC:
        return "Orthographic";
    }
    assert(false);
    return {};
}

bool Config::Graphics::Camera::parse_projection() {
    const auto projection_str_lower = to_lower(projection_str);
    for (const Projection kind : {Projection::PERSPECTIVE, Projection::ORTHOGRAPHIC}) {
        if (projection_str_lower == to_lower(projection_to_string(kind))) {
            projection = kind;
            projection_str = projection_to_string(kind);
            return true;
        }
    }
    return false;
}

bool Config::Graphics::validate() {
    using namespace Constants::Graphics;
    using Projection = Camera::Projection;
    bool ok = true;
    if (!in_range(resolution.x, WINDOW_WIDTH_RANGE)
            || !in_range(resolution.y, WINDOW_HEIGHT_RANGE)) {
        ok = false;
        Log::error("Config::Graphics::resolution {}x{} not within allowed range {}x{}",
                resolution.x, resolution.y, WINDOW_WIDTH_RANGE, WINDOW_HEIGHT_RANGE);
    }
    if (!in_range(fps, FPS_RANGE)) {
        ok = false;
        Log::error("Config::Graphics::fps {} not within allowed range {}", fps, FPS_RANGE);
    }
    if (!camera.parse_projection()) {
        ok = false;
        Log::error("Config::Graphics::camera::projection `{}` is not one of `{}`, `{}`",
                camera.projection_str, Camera::projection_to_string(Projection::PERSPECTIVE),
                Camera::projection_to_string(Projection::ORTHOGRAPHIC));
    }
    if (!in_range(camera.distance_m, CAMERA_DISTANCE_RANGE)) {
        ok = false;
        Log::error("Config::Graphics::camera::distance_m {} not within allowed range {}",
                camera.distance_m, CAMERA_DISTANCE_RANGE);
    }
    if (!in_range(camera.yaw_deg, CAMERA_YAW_DEG_RANGE)) {
        ok = false;
        Log::error("Config::Graphics::camera::yaw_deg {} not within allowed range {}",
                camera.yaw_deg, CAMERA_YAW_DEG_RANGE);
    }
    if (!in_range(camera.pitch_deg, CAMERA_PITCH_DEG_RANGE)) {
        ok = false;
        Log::error("Config::Graphics::camera::pitch_deg {} not within allowed range {}",
                camera.pitch_deg, CAMERA_PITCH_DEG_RANGE);
    }
    if (!in_range(camera.fov_deg, CAMERA_FOV_DEG_RANGE)) {
        ok = false;
        Log::error("Config::Graphics::camera::fov_deg {} not within allowed range {}",
                camera.fov_deg, CAMERA_FOV_DEG_RANGE);
    }
    if (!in_range(panel_update_hz, PANEL_UPDATE_HZ_RANGE)) {
        ok = false;
        Log::error("Config::Graphics::panel_update_hz {} not within allowed range {}",
                panel_update_hz, PANEL_UPDATE_HZ_RANGE);
    }
    if (trails_fade.count() < 0) {
        ok = false;
        Log::error("Config::Graphics::trails_fade_time_s (={}) must be >= 0", trails_fade.count());
    }
    if (!parse_trails_frame()) {
        ok = false;
        Log::error("Config::Graphics::trails_frame `{}` is not one of `{}`, `{}`", trails_frame_str,
                trails_frame_to_string(TrailsFrame::WORLD),
                trails_frame_to_string(TrailsFrame::FOLLOWED));
    }
    if (!parse_color_mode()) {
        ok = false;
        Log::error("Config::Graphics::render::color_mode `{}` is not one of `{}`, `{}`, `{}`, "
                "`{}`, `{}`", color_mode_str, color_mode_to_string(ColorMode::WHITE),
                color_mode_to_string(ColorMode::GROUPS), color_mode_to_string(ColorMode::SPEED),
                color_mode_to_string(ColorMode::DOPPLER),
                color_mode_to_string(ColorMode::DENSITY));
    }
    if (!in_range(exposure_ev, EXPOSURE_EV_RANGE)) {
        ok = false;
        Log::error("Config::Graphics::render::exposure_ev {} not within allowed range {}",
                exposure_ev, EXPOSURE_EV_RANGE);
    }
    if (!(reference_radius_m > 0.0 && std::isfinite(reference_radius_m))) {
        ok = false;
        Log::error("Config::Graphics::render::reference_radius_m (={}) must be > 0 and finite",
                reference_radius_m);
    }
    for (auto& [key, style] : group_styles) {
        if (const auto color = parse_hex_color(style.color_str)) {
            style.color = *color;
        }
        else {
            ok = false;
            Log::error("Config::Graphics::render::groups `{}`: color `{}` is not #rrggbb", key,
                    style.color_str);
        }
        if (!in_range(style.brightness, GROUP_BRIGHTNESS_RANGE)) {
            ok = false;
            Log::error("Config::Graphics::render::groups `{}`: brightness {} not within allowed "
                    "range {}", key, style.brightness, GROUP_BRIGHTNESS_RANGE);
        }
        if (style.radius_m && !(*style.radius_m > 0.0 && std::isfinite(*style.radius_m))) {
            ok = false;
            Log::error("Config::Graphics::render::groups `{}`: radius_m {} must be > 0 and finite",
                    key, *style.radius_m);
        }
        using Constants::Simulation::ALBEDO_MAX;
        if (style.albedo && !(*style.albedo >= 0.0 && *style.albedo <= ALBEDO_MAX)) {
            ok = false;
            Log::error("Config::Graphics::render::groups `{}`: albedo {} must be >= 0 and <= {}",
                    key, *style.albedo, ALBEDO_MAX);
        }
    }
    return ok;
}