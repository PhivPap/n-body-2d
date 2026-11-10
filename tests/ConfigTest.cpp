#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <string>

#include "Body/Body.hpp"
#include "Check.hpp"
#include "Config/Config.hpp"
#include "Logger/Logger.hpp"
#include "TempDir.hpp"
#include "nlohmann/json.hpp"

using json = nlohmann::json;
using SimType = Config::Simulation::SimType;
using ColorMode = Config::Graphics::ColorMode;
using TrailsFrame = Config::Graphics::TrailsFrame;
using Projection = Config::Graphics::Camera::Projection;


namespace {
// A valid config, whose universe is data/universe.csv next to it
json valid_config() {
    return json::parse(R"({
        "IO": {
            "universe_infile": "data/universe.csv",
            "universe_outfile": "output.csv",
            "echo_config": false,
            "echo_bodies": false
        },
        "Simulation": {
            "timestep": 60,
            "iterations": 1000,
            "theta": 0.5,
            "algorithm": "All Pairs",
            "softening_length_m": 1000,
            "threads": 4,
            "realism": {"relativity": true, "all_pairs_relativity": false, "oblateness": false,
                    "precessing_poles": false, "tesseral": false, "tides": false,
                    "fourth_order": false, "extra_force_interval": 8}
        },
        "Graphics": {
            "enabled": false,
            "resolution": [1600, 900],
            "fps": 100,
            "vsync": false,
            "camera": {"projection": "Perspective", "target_m": [1e11, -2e10, 3e9],
                    "distance_m": 2e12, "yaw_deg": -90, "pitch_deg": 60, "fov_deg": 45},
            "show_grid": false,
            "show_commands_panel": true,
            "show_config_panel": true,
            "show_stats_panel": true,
            "show_action_log_panel": true,
            "show_inspector_panel": true,
            "show_legend_panel": true,
            "panel_update_hz": 1,
            "selection": {"show": true, "show_center_of_mass": true, "follow": false,
                    "show_orbit": true},
            "named_bodies": {"show_labels": true, "scale_by_mass": false},
            "trails_fade_time_s": 3,
            "trails_frame": "World",
            "render": {
                "color_mode": "Groups",
                "exposure_ev": 0.5,
                "bloom": true,
                "reference_radius_m": 6.371e6,
                "groups": {
                    "G1-d": {"color": "#c4d6ff", "brightness": 1.0},
                    "star-0": {"color": "#7D6AA8", "brightness": 0.25, "radius_m": 2.5e4,
                               "albedo": 0.05}
                }
            }
        },
        "Bodies": {
            "Sun": {"radius_m": 695700000.0, "relativistic": true},
            "Jupiter": {"radius_m": 71492000.0, "zonal": [0.0146965, 0.0, -0.0005866],
                    "tesseral": [[[1e-8, -2e-8], [3e-8, 4e-8]], [[0, 0], [5e-9, 0], [0, -6e-9]]],
                    "pole": [3.0, 0.0, 4.0], "prime_meridian": [1.0, 2.0, 0.0],
                    "spin_rate_rad_s": 1.76e-4, "moment_of_inertia": 0.254,
                    "love_number": 0.565, "time_lag_s": 1.5, "albedo": 0.538},
            "Io": {}
        }
    })");
}

// The valid config with the value at `pointer` set, or removed
json with(const char* pointer, const json& value) {
    json j = valid_config();
    j[json::json_pointer(pointer)] = value;
    return j;
}

json without(const char* pointer) {
    json j = valid_config();
    const json::json_pointer key(pointer);
    j[key.parent_pointer()].erase(key.back());
    return j;
}

// Writes `text` to config.json in `dir` and parses it
Config parse_text(const fs::path& dir, const std::string& text) {
    const fs::path path = dir / "config.json";
    std::ofstream(path) << text;
    return Config(path);
}

Config parse(const fs::path& dir, const json& j, const Config::RealismOverrides& realism = {}) {
    const fs::path path = dir / "config.json";
    std::ofstream(path) << j.dump(4);
    return Config(path, realism);
}

void test_valid(const fs::path& dir) {
    const Config cfg = parse(dir, valid_config());
    CHECK(cfg.sim.timestep == 60.0);
    CHECK(cfg.sim.iterations == 1000);
    CHECK(cfg.sim.simtype == SimType::ALL_PAIRS);
    CHECK(cfg.sim.theta == 0.5);
    CHECK(!cfg.sim.softening_factor);
    CHECK(cfg.sim.softening_length_m == 1000.0);
    CHECK(cfg.sim.threads == 4);
    CHECK(cfg.sim.realism.relativity && !cfg.sim.realism.oblateness);
    CHECK(cfg.sim.realism.extra_force_interval == 8);
    CHECK(!cfg.graphics.enabled);
    CHECK(cfg.graphics.resolution == sf::Vector2<uint16_t>(1600, 900));
    const Config::Graphics::Camera& camera = cfg.graphics.camera;
    CHECK(camera.projection == Projection::PERSPECTIVE && camera.projection_str == "Perspective");
    CHECK(camera.target_m == sf::Vector3<double>(1e11, -2e10, 3e9));
    CHECK(camera.distance_m == 2e12);
    CHECK(camera.yaw_deg == -90.0 && camera.pitch_deg == 60.0 && camera.fov_deg == 45.0);
    CHECK(cfg.graphics.show_inspector_panel);
    CHECK(cfg.graphics.selection_show_orbit);
    CHECK(cfg.graphics.named_bodies_show_labels);
    CHECK(!cfg.graphics.named_bodies_scale_by_mass);
    CHECK(cfg.graphics.trails_fade.count() == 3.0);
    CHECK(cfg.graphics.trails_frame == TrailsFrame::WORLD
            && cfg.graphics.trails_frame_str == "World");
    CHECK(cfg.graphics.show_legend_panel);
    CHECK(cfg.graphics.color_mode == ColorMode::GROUPS && cfg.graphics.color_mode_str == "Groups");
    CHECK(cfg.graphics.exposure_ev == 0.5);
    CHECK(cfg.graphics.bloom);
    CHECK(cfg.graphics.reference_radius_m == 6.371e6);
    const auto& styles = cfg.graphics.group_styles;
    CHECK(styles.size() == 2);
    CHECK(styles.at("G1-d").color == sf::Color(0xc4, 0xd6, 0xff));
    CHECK(styles.at("G1-d").brightness == 1.f);
    CHECK(styles.at("star-0").color == sf::Color(0x7d, 0x6a, 0xa8));
    CHECK(styles.at("star-0").brightness == 0.25f);
    // A group's radius and albedo are optional
    CHECK(!styles.at("G1-d").radius_m && !styles.at("G1-d").albedo);
    CHECK(styles.at("star-0").radius_m == 2.5e4 && styles.at("star-0").albedo == 0.05);
    CHECK(parse(dir, with("/Graphics/render/groups", json::object()))
                    .graphics.group_styles.empty());

    json j = without("/Simulation/softening_length_m");
    j["Simulation"]["softening_factor"] = 0.01;
    const Config cfg_factor = parse(dir, j);
    CHECK(cfg_factor.sim.softening_factor == 0.01);
    CHECK(!cfg_factor.sim.softening_length_m);
}

// Every field of an entry is optional, and the pole becomes a unit vector
void test_body_data(const fs::path& dir) {
    const Config cfg = parse(dir, valid_config());
    CHECK(cfg.body_data.size() == 3);
    const Config::BodyData& sun = cfg.body_data.at("Sun");
    CHECK(sun.radius_m == 695700000.0 && sun.relativistic && sun.zonal.empty() && !sun.pole);
    const Config::BodyData& jupiter = cfg.body_data.at("Jupiter");
    CHECK(jupiter.radius_m == 71492000.0 && !jupiter.relativistic);
    CHECK(jupiter.zonal == std::vector<double>({0.0146965, 0.0, -0.0005866}));
    CHECK(jupiter.pole && (*jupiter.pole - sf::Vector3<double>(0.6, 0.0, 0.8)).length() < 1e-15);
    const auto tesseral = std::vector<std::vector<std::array<double, 2>>>{
            {{1e-8, -2e-8}, {3e-8, 4e-8}}, {{0.0, 0.0}, {5e-9, 0.0}, {0.0, -6e-9}}};
    CHECK(jupiter.tesseral == tesseral);
    // The prime meridian made normal to the pole, then a unit vector
    CHECK(jupiter.prime_meridian
            && (*jupiter.prime_meridian - sf::Vector3<double>(0.64, 2.0, -0.48) / std::sqrt(4.64))
                               .length() < 1e-15);
    CHECK(jupiter.spin_rate_rad_s == 1.76e-4 && jupiter.moment_of_inertia == 0.254);
    CHECK(jupiter.love_number == 0.565 && jupiter.time_lag_s == 1.5 && jupiter.albedo == 0.538);
    const Config::BodyData& io = cfg.body_data.at("Io");
    CHECK(!io.radius_m && !io.relativistic && io.zonal.empty() && !io.pole);
    CHECK(io.tesseral.empty() && !io.prime_meridian && !io.spin_rate_rad_s);
    CHECK(!io.moment_of_inertia && !io.love_number && !io.time_lag_s && !io.albedo);
    CHECK(parse(dir, with("/Bodies", json::object())).body_data.empty());

    // J2 to J8, a coefficient just below 1, and poles whose lengths would overflow or underflow
    const std::vector<double> zonal = {1e-3, -2e-6, 0.999, 0.0, 1e-7, -0.999, 3e-9};
    CHECK(parse(dir, with("/Bodies/Jupiter/zonal", zonal)).body_data.at("Jupiter").zonal == zonal);
    for (const auto& [pole, unit] : {std::pair{json::array({1e300, 0.0, -1e300}),
                                             sf::Vector3<double>(std::sqrt(0.5), 0.0,
                                                     -std::sqrt(0.5))},
                 std::pair{json::array({0.0, 1e-310, 0.0}), sf::Vector3<double>(0.0, 1.0, 0.0)}}) {
        const auto parsed = parse(dir, with("/Bodies/Jupiter/pole", pole)).body_data.at("Jupiter");
        CHECK((*parsed.pole - unit).length() < 1e-15);
    }
    // Not from JSON, which has no NaN, but from code: a direction with a component that isn't a
    // number is none, wherever the component is (std::max passes over a NaN after the first)
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (const sf::Vector3<double> direction :
            {sf::Vector3<double>(1.0, nan, 0.0), {0.0, 1.0, nan}}) {
        Config::BodyData pole{.pole = direction};
        Config::BodyData meridian{.pole = sf::Vector3<double>(0.0, 0.0, 1.0),
                .prime_meridian = direction};
        CHECK(!pole.validate("nan") && !meridian.validate("nan"));
    }

    // The section alone, from a config file
    std::ofstream(dir / "bodies.json") << valid_config().dump(4);
    const auto read = Config::read_body_data(dir / "bodies.json");
    CHECK(read.size() == 3 && read.at("Sun").relativistic && read.at("Jupiter").pole);
    // Written as a config's Bodies section, which reads back exactly, but for the directions,
    // which their validation may round again
    Config::write_body_data(dir / "written.json", cfg.body_data);
    json rewritten = valid_config();
    rewritten["Bodies"] = json::parse(std::ifstream(dir / "written.json"));
    const Config reread = parse(dir, rewritten);
    CHECK(reread.body_data.size() == 3);
    for (const auto& [id, data] : cfg.body_data) {
        const Config::BodyData& again = reread.body_data.at(id);
        CHECK(again.radius_m == data.radius_m && again.relativistic == data.relativistic);
        CHECK(again.zonal == data.zonal && again.tesseral == data.tesseral);
        const auto near = [](const auto& a, const auto& b) {
            return a.has_value() == b.has_value() && (!a || (*a - *b).length() < 1e-15);
        };
        CHECK(near(again.pole, data.pole) && near(again.prime_meridian, data.prime_meridian));
        CHECK(again.spin_rate_rad_s == data.spin_rate_rad_s);
        CHECK(again.moment_of_inertia == data.moment_of_inertia);
        CHECK(again.love_number == data.love_number && again.time_lag_s == data.time_lag_s);
        CHECK(again.albedo == data.albedo);
    }
    CHECK(json::parse(std::ifstream(dir / "written.json")).at("Io") == json::object());
    json invalid = with("/Bodies/Sun/radius_m", -1.0);
    invalid.erase("Graphics");  // which isn't read
    std::ofstream(dir / "bodies.json") << invalid.dump(4);
    CHECK_THROWS(Config::read_body_data(dir / "bodies.json"));
    // A write that fails only when what was buffered goes out, as on a full disk
    CHECK_THROWS(Config::write_body_data("/dev/full", cfg.body_data));

    // Entries by their bodies' indices, without the ids that match no body (warned about)
    const Bodies bodies({"Sun", "Earth", "Jupiter"}, {2e30, 6e24, 1.9e27},
            {{0.0, 0.0, 0.0}, {1.5e11, 0.0, 0.0}, {7.8e11, 0.0, 0.0}},
            {{0.0, 0.0, 0.0}, {0.0, 3e4, 0.0}, {0.0, 1.3e4, 0.0}});
    const auto indexed = Config::index_body_data(cfg.body_data, bodies);
    CHECK(indexed.size() == 2);
    CHECK(indexed.at(0).index == 0 && indexed.at(0).data.relativistic);
    CHECK(indexed.at(1).index == 2 && indexed.at(1).data.zonal == jupiter.zonal);
    CHECK(Config::index_body_data({}, bodies).empty());
}

// Relative universe paths are relative to the config file, not to the working directory
void test_paths(const fs::path& dir) {
    const fs::path universe = fs::canonical(dir / "data" / "universe.csv");
    CHECK(fs::current_path() != fs::canonical(dir));
    const Config cfg = parse(dir, valid_config());
    CHECK(cfg.io.universe_infile == universe);
    CHECK(cfg.io.universe_outfile == fs::canonical(dir) / "output.csv");
    CHECK(parse(dir, with("/IO/universe_infile", universe.string())).io.universe_infile
            == universe);
}

void test_algorithm_case(const fs::path& dir) {
    const Config cfg = parse(dir, with("/Simulation/algorithm", "bARNES-hUT"));
    CHECK(cfg.sim.simtype == SimType::BARNES_HUT);
    CHECK(cfg.sim.simtype_str == "Barnes-Hut");
    CHECK(parse(dir, with("/Simulation/algorithm", "all pairs")).sim.simtype
            == SimType::ALL_PAIRS);
    // With valid_config()'s relativistic and oblate bodies
#ifdef NBODY_CUDA
    CHECK(parse(dir, with("/Simulation/algorithm", "BARNES-HUT GPU")).sim.simtype
            == SimType::BARNES_HUT_GPU);
#else
    CHECK_THROWS(parse(dir, with("/Simulation/algorithm", "BARNES-HUT GPU")));
#endif
}

// The realism options, each on or off whatever the Bodies section holds: options without data for
// them, or an interval without an extra force, are only warned about
void test_realism(const fs::path& dir) {
    json j = with("/Simulation/realism", {{"relativity", false}, {"all_pairs_relativity", false},
            {"oblateness", true}, {"precessing_poles", false}, {"tesseral", false},
            {"tides", false}, {"fourth_order", false}, {"extra_force_interval", 1}});
    const Config::Simulation::Realism realism = parse(dir, j).sim.realism;
    CHECK(!realism.relativity && realism.oblateness && realism.extra_force_interval == 1);
    j["Bodies"] = json::object();
    CHECK(parse(dir, j).sim.realism.oblateness);
    j["Simulation"]["realism"]["relativity"] = true;
    CHECK(parse(dir, j).sim.realism.relativity);
    j["Simulation"]["realism"] = {{"relativity", false}, {"all_pairs_relativity", false},
            {"oblateness", false}, {"precessing_poles", false}, {"tesseral", false},
            {"tides", false}, {"fourth_order", true}, {"extra_force_interval", 1000}};
    CHECK(parse(dir, j).sim.realism.extra_force_interval == 1000);
    CHECK(parse(dir, j).sim.realism.fourth_order);
    // Between all pairs, with or without relativity (which it refines), on All Pairs only
    j["Simulation"]["realism"]["all_pairs_relativity"] = true;
    CHECK(parse(dir, j).sim.realism.all_pairs_relativity);
    j["Simulation"]["realism"]["relativity"] = true;
    CHECK(parse(dir, j).sim.realism.relativity);
    j["Simulation"]["algorithm"] = "Barnes-Hut";
    CHECK_THROWS(parse(dir, j));
    j["Simulation"]["realism"]["all_pairs_relativity"] = false;
    CHECK(parse(dir, j).sim.realism.relativity);
    // Precessing poles (with or without oblateness, which they refine), tesseral harmonics and
    // tides on the CPU algorithms only
    for (const char* name : {"precessing_poles", "tesseral", "tides"}) {
        for (const char* algorithm : {"All Pairs", "Barnes-Hut"}) {
            j["Simulation"]["algorithm"] = algorithm;
            j["Simulation"]["realism"][name] = true;
            CHECK(parse(dir, j).sim.realism.*Config::Simulation::Realism::option(name)->on);
        }
        j["Simulation"]["algorithm"] = "Barnes-Hut GPU";
        CHECK_THROWS(parse(dir, j));
        j["Simulation"]["realism"][name] = false;
#ifdef NBODY_CUDA
        CHECK(!(parse(dir, j).sim.realism.*Config::Simulation::Realism::option(name)->on));
#endif
    }
    j["Simulation"]["algorithm"] = "All Pairs";
    // Harmonics that are all 0 make no body oblate
    j = with("/Bodies/Jupiter/zonal", std::vector<double>{0.0, 0.0});
    j["Simulation"]["realism"]["oblateness"] = true;
    CHECK(parse(dir, j).body_data.at("Jupiter").zonal.size() == 2);
}

// A run's realism options instead of the config's, validated as the file's, the file unchanged
void test_realism_overrides(const fs::path& dir) {
    using Realism = Config::Simulation::Realism;
    // The options' names are the config's keys
    for (const auto& [name, on, needs, extra_force] : Realism::OPTIONS) {
        json j = with("/Simulation/realism", {{"relativity", false},
                {"all_pairs_relativity", false}, {"oblateness", false},
                {"precessing_poles", false}, {"tesseral", false}, {"tides", false},
                {"fourth_order", false}, {"extra_force_interval", 1}});
        j["Simulation"]["realism"][std::string(name)] = true;
        CHECK(parse(dir, j).sim.realism.*on);
        CHECK(parse(dir, j).sim.realism.options_on() == name);
        CHECK(Realism::option(name) && Realism::option(name)->on == on);
        // What it refines is an option, and acts without it
        CHECK(needs.empty() || (Realism::option(needs) && Realism::option(needs)->needs.empty()));
        CHECK(parse(dir, j).sim.realism.acts(*Realism::option(name)) == needs.empty());
        j["Simulation"]["realism"][std::string(needs.empty() ? name : needs)] = true;
        CHECK(parse(dir, j).sim.realism.acts(*Realism::option(name)));
    }
    CHECK(!Realism::option("tide") && !Realism::option("") && !Realism::option("Relativity"));

    // Each option and the interval alone, the others as the config has them
    const Realism own = parse(dir, valid_config()).sim.realism;
    CHECK(own.relativity && !own.oblateness && own.extra_force_interval == 8);
    Realism realism = parse(dir, valid_config(), {.options = {{"oblateness", true}}}).sim.realism;
    CHECK(realism.relativity && realism.oblateness && realism.extra_force_interval == 8);
    CHECK(realism.options_on() == "relativity, oblateness");
    realism = parse(dir, valid_config(), {.options = {{"relativity", false}}}).sim.realism;
    CHECK(!realism.relativity && !realism.oblateness && realism.options_on() == "none");
    realism = parse(dir, valid_config(), {.extra_force_interval = 1000}).sim.realism;
    CHECK(realism.relativity && !realism.oblateness && realism.extra_force_interval == 1000);
    const std::string file = valid_config().dump(4);
    std::ifstream read(dir / "config.json");
    CHECK(std::string(std::istreambuf_iterator<char>(read), {}) == file);

    // The command line's lists: the options named on, every other off
    using Overrides = Config::RealismOverrides;
    using Options = std::map<std::string, bool>;
    const Options none{{"all_pairs_relativity", false}, {"fourth_order", false},
            {"oblateness", false}, {"precessing_poles", false}, {"relativity", false},
            {"tesseral", false}, {"tides", false}};
    const auto with_on = [&none](const std::vector<std::string>& names) {
        Options options = none;
        for (const std::string& name : names) {
            options[name] = true;
        }
        return options;
    };
    CHECK(Overrides::options_from_list("none") == none);
    CHECK(Overrides::options_from_list("") == none);
    CHECK(Overrides::options_from_list(",") == none);
    CHECK(Overrides::options_from_list("oblateness") == with_on({"oblateness"}));
    CHECK(Overrides::options_from_list(" relativity , oblateness")
            == with_on({"oblateness", "relativity"}));
    CHECK(Overrides::options_from_list("tides,relativity") == with_on({"relativity", "tides"}));
    // Names that aren't options are kept, for the validation to refuse
    Options unknown = with_on({"relativity"});
    unknown["tide"] = true;
    CHECK(Overrides::options_from_list("tide,relativity") == unknown);
    CHECK(Overrides::options_from_list("fourth_order,relativity,all_pairs_relativity")
            == with_on({"all_pairs_relativity", "fourth_order", "relativity"}));
    realism = parse(dir, valid_config(), {.options = Overrides::options_from_list("oblateness"),
            .extra_force_interval = 16}).sim.realism;
    CHECK(!realism.relativity && realism.oblateness && realism.extra_force_interval == 16);
    CHECK(Overrides().empty() && !Overrides({.extra_force_interval = 1}).empty());
    CHECK(!Overrides({.options = none}).empty());

    // Bench's parser
    Realism bench{.relativity = true, .all_pairs_relativity = false, .oblateness = true,
            .precessing_poles = false, .tesseral = false, .tides = false, .fourth_order = true,
            .extra_force_interval = 4};
    CHECK(bench.override_with({.options = Overrides::options_from_list("relativity")}));
    CHECK(bench.relativity && !bench.oblateness && !bench.fourth_order
            && bench.extra_force_interval == 4);
    CHECK(!bench.override_with({.options = Overrides::options_from_list("oblate")}));
    CHECK(!bench.relativity && !bench.oblateness);  // the known ones still taken
}

void test_color_mode_case(const fs::path& dir) {
    const Config cfg = parse(dir, with("/Graphics/render/color_mode", "dOPPLER"));
    CHECK(cfg.graphics.color_mode == ColorMode::DOPPLER);
    CHECK(cfg.graphics.color_mode_str == "Doppler");
    CHECK(parse(dir, with("/Graphics/render/color_mode", "white")).graphics.color_mode
            == ColorMode::WHITE);
    CHECK(parse(dir, with("/Graphics/render/color_mode", "SPEED")).graphics.color_mode
            == ColorMode::SPEED);
    CHECK(parse(dir, with("/Graphics/render/color_mode", "Density")).graphics.color_mode
            == ColorMode::DENSITY);
}

void test_trails_frame_case(const fs::path& dir) {
    const Config cfg = parse(dir, with("/Graphics/trails_frame", "fOLLOWED"));
    CHECK(cfg.graphics.trails_frame == TrailsFrame::FOLLOWED
            && cfg.graphics.trails_frame_str == "Followed");
    CHECK(parse(dir, with("/Graphics/trails_frame", "world")).graphics.trails_frame
            == TrailsFrame::WORLD);
}

void test_projection_case(const fs::path& dir) {
    const Config cfg = parse(dir, with("/Graphics/camera/projection", "oRTHOGRAPHIC"));
    CHECK(cfg.graphics.camera.projection == Projection::ORTHOGRAPHIC);
    CHECK(cfg.graphics.camera.projection_str == "Orthographic");
    CHECK(parse(dir, with("/Graphics/camera/projection", "perspective")).graphics.camera.projection
            == Projection::PERSPECTIVE);
}

// The camera's ranges are inclusive: the poles, any yaw within a turn either way
void test_camera_limits(const fs::path& dir) {
    for (const double pitch : {-90.0, 0.0, 90.0}) {
        CHECK(parse(dir, with("/Graphics/camera/pitch_deg", pitch)).graphics.camera.pitch_deg
                == pitch);
    }
    for (const double yaw : {-360.0, 360.0}) {
        CHECK(parse(dir, with("/Graphics/camera/yaw_deg", yaw)).graphics.camera.yaw_deg == yaw);
    }
    CHECK(parse(dir, with("/Graphics/camera/fov_deg", 1.0)).graphics.camera.fov_deg == 1.0);
    CHECK(parse(dir, with("/Graphics/camera/fov_deg", 120.0)).graphics.camera.fov_deg == 120.0);
    CHECK(parse(dir, with("/Graphics/camera/distance_m", 1e-9)).graphics.camera.distance_m
            == 1e-9);
}

void test_invalid(const fs::path& dir) {
    fmt::println("Invalid configs, the errors below are expected:");
    CHECK_THROWS(parse(dir, without("/IO/echo_config")));
    CHECK_THROWS(parse(dir, without("/Simulation/timestep")));
    CHECK_THROWS(parse(dir, without("/Graphics/selection/follow")));
    CHECK_THROWS(parse(dir, without("/Graphics/show_inspector_panel")));
    CHECK_THROWS(parse(dir, without("/Graphics/selection/show_orbit")));
    CHECK_THROWS(parse(dir, without("/Graphics/named_bodies/show_labels")));
    CHECK_THROWS(parse(dir, without("/Graphics/named_bodies/scale_by_mass")));
    CHECK_THROWS(parse(dir, with("/IO/universe_infile", "missing.csv")));
    CHECK_THROWS(parse(dir, with("/Simulation/algorithm", "Barnes Hut")));
    CHECK_THROWS(parse(dir, with("/Simulation/softening_factor", 0.01)));  // both softenings
    CHECK_THROWS(parse(dir, without("/Simulation/softening_length_m")));  // neither
    CHECK_THROWS(parse(dir, with("/Simulation/softening_length_m", -1.0)));
    CHECK_THROWS(parse(dir, with("/Simulation/timestep", 0.0)));
    CHECK_THROWS(parse(dir, with("/Simulation/timestep", 1e20)));
    CHECK_THROWS(parse(dir, without("/Simulation/realism")));
    for (const char* key : {"relativity", "all_pairs_relativity", "oblateness",
                 "precessing_poles", "tesseral", "tides", "fourth_order",
                 "extra_force_interval"}) {
        CHECK_THROWS(parse(dir, without(fmt::format("/Simulation/realism/{}", key).c_str())));
    }
    CHECK_THROWS(parse(dir, with("/Simulation/realism", true)));
    CHECK_THROWS(parse(dir, with("/Simulation/realism/relativity", "yes")));
    for (const int interval : {0, 1001, -1}) {
        CHECK_THROWS(parse(dir, with("/Simulation/realism/extra_force_interval", interval)));
    }
    // Overrides as the file's options
    CHECK_THROWS(parse(dir, valid_config(), {.options = {{"tide", true}}}));
    CHECK_THROWS(parse(dir, valid_config(), {.options = {{"tide", false}}}));
    CHECK_THROWS(parse(dir, valid_config(), {.options = {{"Relativity", true}}}));
    CHECK_THROWS(parse(dir, valid_config(),
            {.options = Config::RealismOverrides::options_from_list("relativity,tide")}));
    CHECK_THROWS(parse(dir, valid_config(),
            {.options = Config::RealismOverrides::options_from_list("none,relativity")}));
    for (const uint32_t interval : {0u, 1001u}) {
        CHECK_THROWS(parse(dir, valid_config(), {.extra_force_interval = interval}));
    }
    CHECK_THROWS(parse(dir, with("/Simulation/algorithm", "Barnes-Hut"),
            {.options = {{"all_pairs_relativity", true}}}));
    CHECK_THROWS(parse(dir, without("/Graphics/render")));
    CHECK_THROWS(parse(dir, without("/Graphics/show_legend_panel")));
    CHECK_THROWS(parse(dir, without("/Graphics/render/groups")));
    CHECK_THROWS(parse(dir, without("/Graphics/render/bloom")));
    CHECK_THROWS(parse(dir, with("/Graphics/render/groups", json::array())));
    CHECK_THROWS(parse(dir, without("/Graphics/render/groups/G1-d/brightness")));
    CHECK_THROWS(parse(dir, with("/Graphics/render/color_mode", "Rainbow")));
    CHECK_THROWS(parse(dir, without("/Graphics/trails_frame")));
    CHECK_THROWS(parse(dir, with("/Graphics/trails_frame", "Screen")));
    for (const char* color : {"#12345", "red", "#gg0000", "12345678", "#1234567", "#-12345"}) {
        CHECK_THROWS(parse(dir, with("/Graphics/render/groups/G1-d/color", color)));
    }
    CHECK_THROWS(parse(dir, with("/Graphics/render/groups/G1-d/brightness", -0.1)));
    CHECK_THROWS(parse(dir, with("/Graphics/render/groups/G1-d/brightness", 16.1)));
    // A group's radius above 0 and finite, its albedo within its range, both numbers
    CHECK_THROWS(parse(dir, with("/Graphics/render/groups/G1-d/radius_m", 0.0)));
    CHECK_THROWS(parse(dir, with("/Graphics/render/groups/G1-d/radius_m", -3.0)));
    CHECK_THROWS(parse(dir, with("/Graphics/render/groups/G1-d/radius_m", "big")));
    CHECK_THROWS(parse(dir, with("/Graphics/render/groups/G1-d/albedo", -0.01)));
    CHECK_THROWS(parse(dir, with("/Graphics/render/groups/G1-d/albedo", 2.01)));
    CHECK(parse(dir, with("/Graphics/render/groups/G1-d/albedo", 0.0))
                    .graphics.group_styles.at("G1-d").albedo == 0.0);
    CHECK(parse(dir, with("/Graphics/render/groups/G1-d/radius_m", 1e-3))
                    .graphics.group_styles.at("G1-d").radius_m == 1e-3);
    CHECK_THROWS(parse(dir, with("/Graphics/render/exposure_ev", 10.5)));
    CHECK_THROWS(parse(dir, with("/Graphics/render/exposure_ev", -10.5)));
    // The cues: a reference radius above 0; the depth cue of configs generated before it was
    // fixed at 2 is ignored, whatever its value
    CHECK(parse(dir, with("/Graphics/render/depth_cue", 9.0)).graphics.reference_radius_m
            == 6.371e6);
    CHECK_THROWS(parse(dir, without("/Graphics/render/reference_radius_m")));
    CHECK_THROWS(parse(dir, with("/Graphics/render/reference_radius_m", 0.0)));
    CHECK_THROWS(parse(dir, with("/Graphics/render/reference_radius_m", -1.0)));
    // The camera, which pixel_scale was before it
    CHECK_THROWS(parse(dir, without("/Graphics/camera")));
    for (const char* key : {"projection", "target_m", "distance_m", "yaw_deg", "pitch_deg",
                 "fov_deg"}) {
        CHECK_THROWS(parse(dir, without(fmt::format("/Graphics/camera/{}", key).c_str())));
    }
    CHECK_THROWS(parse(dir, with("/Graphics/camera/projection", "Fisheye")));
    CHECK_THROWS(parse(dir, with("/Graphics/camera/target_m", json::array({1.0, 2.0}))));
    CHECK_THROWS(parse(dir, with("/Graphics/camera/target_m", 0.0)));
    // A number beyond a double's range, which the parser refuses, as JSON has no infinities
    std::string infinite = with("/Graphics/camera/target_m/1", 4321.0).dump(4);
    infinite.replace(infinite.find("4321.0"), 6, "1e400");
    CHECK_THROWS(parse_text(dir, infinite));
    CHECK_THROWS(parse(dir, with("/Graphics/camera/distance_m", 0.0)));
    CHECK_THROWS(parse(dir, with("/Graphics/camera/distance_m", -1e12)));
    CHECK_THROWS(parse(dir, with("/Graphics/camera/distance_m", 1e55)));
    CHECK_THROWS(parse(dir, with("/Graphics/camera/yaw_deg", 360.5)));
    CHECK_THROWS(parse(dir, with("/Graphics/camera/pitch_deg", 90.5)));
    CHECK_THROWS(parse(dir, with("/Graphics/camera/pitch_deg", -91.0)));
    CHECK_THROWS(parse(dir, with("/Graphics/camera/fov_deg", 0.5)));
    CHECK_THROWS(parse(dir, with("/Graphics/camera/fov_deg", 150.0)));
    json old = without("/Graphics/camera");  // a config from before the camera
    old["Graphics"]["pixel_scale"] = 1e9;
    CHECK_THROWS(parse(dir, old));
    // The Bodies section
    CHECK_THROWS(parse(dir, without("/Bodies")));
    CHECK_THROWS(parse(dir, with("/Bodies", json::array())));
    CHECK_THROWS(parse(dir, with("/Bodies/Io", 5.0)));
    for (const double radius : {0.0, -7e7}) {
        CHECK_THROWS(parse(dir, with("/Bodies/Sun/radius_m", radius)));
    }
    CHECK_THROWS(parse(dir, with("/Bodies/Sun/radius_m", "big")));
    CHECK_THROWS(parse(dir, with("/Bodies/Sun/relativistic", "yes")));
    CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/zonal", std::vector<double>(8, 1e-3))));
    for (const double j : {1.0, -1.5}) {
        CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/zonal/1", j)));
    }
    CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/zonal", 1e-3)));
    CHECK_THROWS(parse(dir, without("/Bodies/Jupiter/radius_m")));  // which the harmonics need
    CHECK_THROWS(parse(dir, without("/Bodies/Jupiter/pole")));      // as they do the pole
    for (const json& pole : {json::array({0.0, 0.0, 0.0}), json::array({1.0, 2.0}),
                 json::array({1.0, 2.0, 3.0, 4.0}), json("north")}) {
        CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/pole", pole)));
    }
    // Tesseral harmonics: n orders of degree n, at most to the 8th, each below 1, with the radius,
    // the pole, the prime meridian and the spin rate
    CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/tesseral/1", json::array({{0, 0}, {0, 0}}))));
    CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/tesseral/0/1", json::array({1e-8}))));
    CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/tesseral/0/1", 1e-8)));
    CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/tesseral/0/1/1", 1.0)));
    CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/tesseral/0/0/0", -1.0)));
    json degrees = json::array();
    for (int n = 2; n <= 9; n++) {
        degrees.push_back(json(std::vector<std::array<double, 2>>(n, {0.0, 0.0})));
    }
    CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/tesseral", degrees)));
    degrees.erase(degrees.end() - 1);
    CHECK(parse(dir, with("/Bodies/Jupiter/tesseral", degrees)).body_data.at("Jupiter")
                    .tesseral.size() == 7);
    for (const char* key : {"radius_m", "pole", "prime_meridian", "spin_rate_rad_s"}) {
        json j = without(fmt::format("/Bodies/Jupiter/{}", key).c_str());
        j["Bodies"]["Jupiter"].erase("zonal");  // which needs the radius and the pole too
        j["Bodies"]["Jupiter"].erase("moment_of_inertia");  // which needs the radius and spin
        j["Bodies"]["Jupiter"].erase("love_number");        // which needs the radius
        j["Bodies"]["Jupiter"].erase("time_lag_s");
        if (std::string_view(key) == "pole") {
            j["Bodies"]["Jupiter"].erase("prime_meridian");  // which needs the pole too
            j["Bodies"]["Jupiter"].erase("spin_rate_rad_s");
        }
        CHECK_THROWS(parse(dir, j));
        j["Bodies"]["Jupiter"].erase("tesseral");
        CHECK(parse(dir, j).body_data.at("Jupiter").tesseral.empty());
    }
    // The prime meridian: a direction away from the pole, with a pole
    for (const json& meridian : {json::array({0.0, 0.0, 0.0}), json::array({3.0, 0.0, 4.0}),
                 json::array({-3e-7, 0.0, -4e-7}), json::array({1.0, 2.0})}) {
        CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/prime_meridian", meridian)));
    }
    CHECK_THROWS(parse(dir, with("/Bodies/Sun/prime_meridian", json::array({1.0, 0.0, 0.0}))));
    // The spin: a rate of at least 0 about a pole, a moment of inertia in (0, 1] with a radius
    // and a rate above 0
    for (const double rate : {-1e-5, std::numeric_limits<double>::infinity()}) {
        CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/spin_rate_rad_s", rate)));
    }
    CHECK_THROWS(parse(dir, with("/Bodies/Sun/spin_rate_rad_s", 2.9e-6)));  // no pole
    for (const double moment : {0.0, -0.3, 1.01}) {
        CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/moment_of_inertia", moment)));
    }
    CHECK(parse(dir, with("/Bodies/Jupiter/moment_of_inertia", 1.0)).body_data.at("Jupiter")
                    .moment_of_inertia == 1.0);
    json still = with("/Bodies/Jupiter/spin_rate_rad_s", 0.0);
    CHECK_THROWS(parse(dir, still));  // a moment of inertia needs a spin
    still["Bodies"]["Jupiter"].erase("moment_of_inertia");
    CHECK(parse(dir, still).body_data.at("Jupiter").spin_rate_rad_s == 0.0);
    // Tides: a Love number in [0, 1.5] with a radius, a time lag of at least 0 with a Love number
    for (const double k2 : {-0.1, 1.6}) {
        CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/love_number", k2)));
    }
    CHECK(parse(dir, with("/Bodies/Jupiter/love_number", 0.0)).body_data.at("Jupiter")
                    .love_number == 0.0);
    CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/time_lag_s", -1.0)));
    CHECK_THROWS(parse(dir, with("/Bodies/Io/love_number", 0.03)));  // no radius
    CHECK_THROWS(parse(dir, with("/Bodies/Sun/time_lag_s", 600.0)));  // no Love number
    CHECK(parse(dir, with("/Bodies/Sun/love_number", 0.03)).body_data.at("Sun").love_number);
    // An albedo in [0, 2], needing nothing else
    for (const double albedo : {-0.01, 2.01}) {
        CHECK_THROWS(parse(dir, with("/Bodies/Jupiter/albedo", albedo)));
    }
    CHECK(parse(dir, with("/Bodies/Io/albedo", 0.63)).body_data.at("Io").albedo == 0.63);
    CHECK(parse(dir, with("/Bodies/Io/albedo", 0.0)).body_data.at("Io").albedo == 0.0);
}
}  // namespace


int main() {
    Log::verbosity = Log::Verbosity::WARNING;
    const TempDir dir;
    fs::create_directory(dir.path / "data");
    std::ofstream(dir.path / "data" / "universe.csv") << "id,mass,x,y,vel_x,vel_y\n"
                                                      << "sun,2e30,0,0,0,0\n";

    test_valid(dir.path);
    test_body_data(dir.path);
    test_paths(dir.path);
    test_algorithm_case(dir.path);
    test_realism(dir.path);
    test_realism_overrides(dir.path);
    test_color_mode_case(dir.path);
    test_trails_frame_case(dir.path);
    test_projection_case(dir.path);
    test_camera_limits(dir.path);
    test_invalid(dir.path);
    return Check::result();
}
