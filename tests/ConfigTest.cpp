#include <algorithm>
#include <cstdio>
#include <fcntl.h>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

#include "Body/Body.hpp"
#include "Check.hpp"
#include "Config/Config.hpp"
#include "Constants/Constants.hpp"
#include "Logger/Logger.hpp"
#include "TempDir.hpp"
#include "fmt/ranges.h"
#include "nlohmann/json.hpp"

using json = nlohmann::json;
using SimType = Config::Simulation::SimType;
using ColorMode = Config::Graphics::ColorMode;
using TrailsFrame = Config::Graphics::TrailsFrame;
using Projection = Config::Graphics::Camera::Projection;


namespace {
json committed;  // scenarios/solar-system.json, which has every key

// The committed config, changed to what the tests look for: a universe of its own, which is
// data/universe.csv next to it, and bodies, groups and realism options that show all kinds of data
json valid_config() {
    json j = committed;
    j["IO"].update({{"universe_infile", "data/universe.csv"}, {"universe_outfile", "output.csv"},
            {"echo_config", false}});
    j["Simulation"]["softening_length_m"] = 1000;
    j["Simulation"]["realism"].update({{"relativity", true}, {"extra_force_interval", 8}});
    j["Graphics"]["enabled"] = false;
    j["Graphics"]["camera"]["target_m"] = {1e11, -2e10, 3e9};
    j["Graphics"]["named_bodies"]["scale_by_mass"] = false;
    j["Graphics"]["render"]["exposure_ev"] = 0.5;
    j["Graphics"]["render"]["groups"] = json::parse(R"({
        "G1-d": {"color": "#c4d6ff", "brightness": 1.0},
        "star-0": {"color": "#7D6AA8", "brightness": 0.25, "radius_m": 2.5e4, "albedo": 0.05}
    })");
    j["Bodies"] = json::parse(R"({
        "Sun": {"radius_m": 695700000.0, "relativistic": true},
        "Jupiter": {"radius_m": 71492000.0, "zonal": [0.0146965, 0.0, -0.0005866],
                "tesseral": [[[1e-8, -2e-8], [3e-8, 4e-8]], [[0, 0], [5e-9, 0], [0, -6e-9]]],
                "pole": [3.0, 0.0, 4.0], "prime_meridian": [1.0, 2.0, 0.0],
                "spin_rate_rad_s": 1.76e-4, "moment_of_inertia": 0.254,
                "love_number": 0.565, "time_lag_s": 1.5, "albedo": 0.538},
        "Io": {}
    })");
    return j;
}

// The valid config with the value at `pointer` set, or removed
json with(const std::string& pointer, const json& value) {
    json j = valid_config();
    j[json::json_pointer(pointer)] = value;
    return j;
}

json without(const std::string& pointer) {
    json j = valid_config();
    const json::json_pointer key(pointer);
    j[key.parent_pointer()].erase(key.back());
    return j;
}

// The valid config with the realism options `on`, every other one off, and the extra forces every
// step
json with_realism(const std::vector<std::string>& on) {
    json j = valid_config();
    json& realism = j["Simulation"]["realism"];
    for (json& value : realism) {
        value = value.is_boolean() ? json(false) : json(1);
    }
    for (const std::string& option : on) {
        realism[option] = true;
    }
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

// What `run` prints
std::string printed(const fs::path& dir, const auto& run) {
    const fs::path path = dir / "printed.txt";
    std::fflush(stdout);
    const int terminal = dup(STDOUT_FILENO);
    const int file = creat(path.c_str(), 0600);
    dup2(file, STDOUT_FILENO);
    close(file);
    run();
    std::fflush(stdout);
    dup2(terminal, STDOUT_FILENO);
    close(terminal);
    std::ifstream read(path);
    return std::string(std::istreambuf_iterator<char>(read), {});
}

// The errors that `run` logs, "Config::Graphics::fps is missing", if it logs any and then throws
std::vector<std::string> errors(const fs::path& dir, const auto& run) {
    bool thrown = false;
    std::istringstream text(printed(dir, [&run, &thrown] {
        try {
            run();
        }
        catch (const std::runtime_error&) {
            thrown = true;
        }
    }));
    std::vector<std::string> logged;
    for (std::string line; std::getline(text, line);) {
        if (const size_t at = line.find("[Error] "); at != line.npos) {
            logged.push_back(line.substr(at + 8));
        }
    }
    CHECK(thrown == !logged.empty());
    return logged;
}

// What errors call the key at a JSON pointer: Config::Graphics::render::bloom, or of an entry
// Config::Bodies `Sun`: radius_m
std::string full_name(const std::string& pointer) {
    std::string name = "Config";
    std::istringstream parts(pointer.substr(1));
    for (std::string part; std::getline(parts, part, '/');) {
        const bool is_id = name == "Config::Bodies" || name.ends_with("::groups");
        name += is_id ? " `" + part + "`:" : (name.ends_with(':') ? " " : "::") + part;
    }
    return name;
}

// Checks that `run` logs these errors, in any order, and no others
void check_errors(const fs::path& dir, const auto& run, std::vector<std::string> expected) {
    std::vector<std::string> logged = errors(dir, run);
    std::ranges::sort(logged);
    std::ranges::sort(expected);
    CHECK(logged == expected);
    if (logged != expected) {
        fmt::println("  logged:\n    {}\n  expected:\n    {}", fmt::join(logged, "\n    "),
                fmt::join(expected, "\n    "));
    }
}

// Checks that a config with this value, which isn't of the key's type, is refused for that alone
void check_mistyped(const fs::path& dir, const std::string& pointer, const json& value) {
    const std::vector<std::string> logged = errors(dir, [&] { parse(dir, with(pointer, value)); });
    const bool only_that = logged.size() == 1
                           && logged[0].starts_with(full_name(pointer) + " must be ")
                           && logged[0].ends_with(", not " + value.dump());
    CHECK(only_that);
    if (!only_that) {
        fmt::println("  {} = {}:\n    {}", pointer, value.dump(), fmt::join(logged, "\n    "));
    }
}

void test_valid(const fs::path& dir) {
    const json j = valid_config();
    const Config cfg = parse(dir, j);
    const json& j_sim = j["Simulation"];
    CHECK(cfg.sim.timestep == j_sim["timestep"]);
    CHECK(cfg.sim.iterations == j_sim["iterations"]);
    CHECK(cfg.sim.simtype == SimType::ALL_PAIRS && cfg.sim.simtype_str == "All Pairs");
    CHECK(cfg.sim.theta == j_sim["theta"]);
    CHECK(!cfg.sim.softening_factor);
    CHECK(cfg.sim.softening_length_m == 1000.0);
    CHECK(cfg.sim.threads == j_sim["threads"]);
    CHECK(cfg.sim.realism.relativity && !cfg.sim.realism.oblateness);
    CHECK(cfg.sim.realism.extra_force_interval == 8);
    const json& j_graphics = j["Graphics"];
    CHECK(!cfg.graphics.enabled);
    CHECK(cfg.graphics.resolution.x == j_graphics["resolution"][0]
            && cfg.graphics.resolution.y == j_graphics["resolution"][1]);
    CHECK(cfg.graphics.fps == j_graphics["fps"]);
    CHECK(cfg.graphics.panel_update_hz == j_graphics["panel_update_hz"]);
    const Config::Graphics::Camera& camera = cfg.graphics.camera;
    const json& j_camera = j_graphics["camera"];
    CHECK(camera.projection == Projection::PERSPECTIVE && camera.projection_str == "Perspective");
    CHECK(camera.target_m == sf::Vector3<double>(1e11, -2e10, 3e9));
    CHECK(camera.distance_m == j_camera["distance_m"]);
    CHECK(camera.yaw_deg == j_camera["yaw_deg"] && camera.pitch_deg == j_camera["pitch_deg"]
            && camera.fov_deg == j_camera["fov_deg"]);
    CHECK(cfg.graphics.show_inspector_panel);
    CHECK(cfg.graphics.selection_show_orbit);
    CHECK(cfg.graphics.named_bodies_show_labels);
    CHECK(!cfg.graphics.named_bodies_scale_by_mass);
    CHECK(cfg.graphics.trails_fade.count() == j_graphics["trails_fade_time_s"]);
    CHECK(cfg.graphics.trails_frame == TrailsFrame::WORLD
            && cfg.graphics.trails_frame_str == "World");
    CHECK(cfg.graphics.show_legend_panel);
    CHECK(cfg.graphics.color_mode == ColorMode::GROUPS && cfg.graphics.color_mode_str == "Groups");
    CHECK(cfg.graphics.exposure_ev == 0.5);
    CHECK(cfg.graphics.bloom);
    CHECK(cfg.graphics.reference_radius_m == j_graphics["render"]["reference_radius_m"]);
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

    json by_factor = without("/Simulation/softening_length_m");
    by_factor["Simulation"]["softening_factor"] = 0.01;
    const Config cfg_factor = parse(dir, by_factor);
    CHECK(cfg_factor.sim.softening_factor == 0.01);
    CHECK(!cfg_factor.sim.softening_length_m);

    const auto echoed = [&dir](bool echo) {
        return printed(dir, [&] { parse(dir, with("/IO/echo_config", echo)); });
    };
    CHECK(echoed(true).starts_with("Configuration:") && echoed(false).empty());
}

// The JSON pointers of the keys of the IO, Simulation and Graphics sections
std::vector<std::string> section_keys() {
    const json j = valid_config();
    std::vector<std::string> objects = {"/IO", "/Simulation", "/Graphics"};
    std::vector<std::string> keys;
    while (!objects.empty()) {
        const std::string object = objects.back();
        objects.pop_back();
        for (const auto& [key, value] : j.at(json::json_pointer(object)).items()) {
            const bool holds_keys = value.is_object() && key != "groups";
            (holds_keys ? objects : keys).push_back(object + "/" + key);
        }
    }
    return keys;
}

// The committed config has every key, and all are required but one of the softening's two: a config
// without one, or with a null for it, is refused for that and nothing else
void test_every_key(const fs::path& dir) {
    const std::vector<std::string> keys = section_keys();
    std::set<std::string> pointers;  // the keys, and the objects and sections that hold them
    for (const std::string& key : keys) {
        for (size_t end = key.size(); end != 0; end = key.rfind('/', end - 1)) {
            pointers.insert(key.substr(0, end));
        }
    }
    for (const std::string& pointer : pointers) {
        std::vector<std::string> missing;  // of an object, all of its keys
        for (const std::string& key : keys) {
            if (key == pointer || key.starts_with(pointer + "/")) {
                missing.push_back(key == "/Simulation/softening_length_m"
                                          ? "Config::Simulation needs exactly one of "
                                            "softening_factor and softening_length_m"
                                          : full_name(key) + " is missing");
            }
        }
        check_errors(dir, [&] { parse(dir, without(pointer)); }, missing);
        if (pointer != "/Simulation") {  // which then lacks a softening too
            check_mistyped(dir, pointer, nullptr);
        }
    }
    // An entry's keys may be left out, most of them, but be nothing else either
    const json valid = valid_config();
    for (const std::string entry :
            {"/Bodies/Sun", "/Bodies/Jupiter", "/Graphics/render/groups/star-0"}) {
        for (const auto& [key, _] : valid.at(json::json_pointer(entry)).items()) {
            check_mistyped(dir, entry + "/" + key, json::object({{"a", 1}}));
        }
    }
}

// Each switch fills a member of its own: flipping one changes its line of the print and no other
void test_switches(const fs::path& dir) {
    const auto print = [&dir](const json& j) {
        const Config cfg = parse(dir, j);
        std::istringstream text(
                cfg.io.to_string() + cfg.sim.to_string() + cfg.graphics.to_string());
        std::vector<std::string> lines;
        for (std::string line; std::getline(text, line);) {
            std::erase(line, ' ');
            lines.push_back(line);
        }
        return lines;
    };
    const json j = valid_config();
    const std::vector<std::string> before = print(j);
    for (const std::string& key : section_keys()) {
        const json& value = j.at(json::json_pointer(key));
        if (!value.is_boolean() || key == "/IO/echo_config") {
            continue;
        }
        const std::vector<std::string> after = print(with(key, !value.get<bool>()));
        std::vector<std::string> changed;
        for (size_t k = 0; k < before.size(); k++) {
            if (after.at(k) != before[k]) {
                changed.push_back(after[k]);
            }
        }
        std::string label = key.substr(key.find('/', 1) + 1);  // render.bloom
        std::ranges::replace(label, '/', '.');
        CHECK(changed == std::vector{fmt::format("{}:{}", label, !value.get<bool>())});
        if (changed.size() != 1) {
            fmt::println("  {} changes {}", key, fmt::join(changed, ", "));
        }
    }
}

// Everything wrong is reported at once, by its full name: missing and mistyped keys, and values out
// of range. What couldn't be read isn't complained about otherwise.
void test_all_errors(const fs::path& dir) {
    json j = valid_config();
    j["IO"].erase("echo_bodies");
    j["IO"]["universe_infile"] = 5;
    j["Simulation"]["timestep"] = "60";
    j["Simulation"]["theta"] = -1;
    j["Simulation"]["realism"]["tides"] = "on";
    j["Simulation"]["softening_factor"] = 0.5;
    j["Graphics"]["resolution"] = {1600};
    j["Graphics"]["fps"] = 0;
    j["Graphics"]["camera"]["target_m"] = {1, 2};
    j["Graphics"]["camera"]["projection"] = "Fisheye";
    j["Graphics"]["selection"] = true;  // once, not for each of its keys
    j["Graphics"]["render"]["groups"]["G1-d"].erase("color");
    j["Graphics"]["render"]["groups"]["G1-d"]["brightness"] = 17;
    j["Graphics"]["render"]["groups"]["star-0"] = 1;
    j["Bodies"]["Io"] = {5};
    j["Bodies"]["Sun"].update({{"relativistic", "yes"}, {"albedo", 3}});
    // Which the harmonics, the prime meridian and the moment of inertia need
    j["Bodies"]["Jupiter"].update({{"radius_m", "big"}, {"pole", {0, 0, 1, 0}},
            {"spin_rate_rad_s", nullptr}, {"time_lag_s", -1}});
    check_errors(dir, [&] { parse(dir, j); },
            {"Config::IO::echo_bodies is missing",
                    "Config::IO::universe_infile must be a string, not 5",
                    "Config::Simulation::timestep must be a number, not \"60\"",
                    "Config::Simulation::theta -1 not within allowed range [0, 100]",
                    "Config::Simulation::realism::tides must be true or false, not \"on\"",
                    "Config::Simulation::softening_factor 0.5 not within allowed range [0, 0.2]",
                    "Config::Simulation needs exactly one of softening_factor and "
                    "softening_length_m",
                    "Config::Graphics::resolution must be [width, height], whole numbers from 0 "
                    "to 65535, not [1600]",
                    "Config::Graphics::fps 0 not within allowed range [1, 512]",
                    "Config::Graphics::camera::target_m must be [x, y, z], not [1,2]",
                    "Config::Graphics::camera::projection `Fisheye` is not one of `Perspective`, "
                    "`Orthographic`",
                    "Config::Graphics::selection must be an object, not true",
                    "Config::Graphics::render::groups `G1-d`: color is missing",
                    "Config::Graphics::render::groups `G1-d`: brightness 17 not within allowed "
                    "range [0, 16]",
                    "Config::Graphics::render::groups `star-0`: must be an object, not 1",
                    "Config::Bodies `Io`: must be an object, not [5]",
                    "Config::Bodies `Jupiter`: pole must be [x, y, z], not [0,0,1,0]",
                    "Config::Bodies `Jupiter`: radius_m must be a number, not \"big\"",
                    "Config::Bodies `Jupiter`: spin_rate_rad_s must be a number, not null",
                    "Config::Bodies `Jupiter`: time_lag_s must be >= 0",
                    "Config::Bodies `Sun`: albedo 3 must be >= 0 and <= 2",
                    "Config::Bodies `Sun`: relativistic must be true or false, not \"yes\""});
    // Nor warned about: relativity is on, and whether the Sun is relativistic isn't known
    const std::string text = printed(dir, [&] { CHECK_THROWS(parse(dir, j)); });
    CHECK(text.find("[Warning]") == text.npos);
    // A section with a key that couldn't be read is marked as invalid
    j = without("/Bodies");
    j["Graphics"].erase("fps");
    Log::verbosity = Log::Verbosity::INFO;
    const std::string marks = printed(dir, [&] { CHECK_THROWS(parse(dir, j)); });
    Log::verbosity = Log::Verbosity::WARNING;
    for (const char* mark : {"IO Configuration: ✅", "Simulation Configuration: ✅",
                 "Graphics Configuration: ❌", "Bodies Configuration: ❌"}) {
        CHECK(marks.find(mark) != marks.npos);
    }
    // One message for a file that is no JSON, or isn't there
    const std::string path = (dir / "config.json").string();
    const std::vector<std::string> not_json =
            errors(dir, [&] { parse_text(dir, "{\"IO\": }"); });
    CHECK(not_json.size() == 1
            && not_json[0].starts_with("`" + path + "` is not JSON: parse error at line 1, "
                                                    "column 8"));
    check_errors(dir, [&] { parse_text(dir, "[]"); }, {"`" + path + "` is not a JSON object"});
    const std::string missing = (dir / "missing.json").string();
    check_errors(dir, [&] { Config config(missing); }, {"Can't open `" + missing + "`"});
}

// A number that a key's type can't hold is refused as it is written, not cut or wrapped into one
// that is valid, while a whole number may be written as any number is
void test_numbers(const fs::path& dir) {
    for (const std::string key : {"/Simulation/iterations", "/Simulation/threads",
                 "/Simulation/realism/extra_force_interval", "/Graphics/fps"}) {
        for (const json& value : {json(-1), json(1.5), json(-0.5), json(1e20), json(true)}) {
            check_mistyped(dir, key, value);
        }
    }
    check_mistyped(dir, "/Graphics/fps", 65536 + 100);
    check_mistyped(dir, "/Simulation/realism/extra_force_interval", (uint64_t{1} << 32) + 1);
    check_mistyped(dir, "/Graphics/resolution", {65536 + 1600, 900});
    check_mistyped(dir, "/Graphics/resolution", {1600, 900.5});
    check_mistyped(dir, "/Graphics/panel_update_hz", true);
    check_mistyped(dir, "/Simulation/theta", false);
    CHECK(parse(dir, with("/Graphics/fps", 100.0)).graphics.fps == 100);
    CHECK(parse(dir, with("/Simulation/iterations", 1e10)).sim.iterations == 10'000'000'000);
    constexpr uint64_t most = std::numeric_limits<uint64_t>::max();
    CHECK(parse(dir, with("/Simulation/iterations", most)).sim.iterations == most);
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
    CHECK(parse(dir, with("/IO/universe_outfile", "data/../new.csv")).io.universe_outfile
            == fs::canonical(dir) / "new.csv");
}

void test_algorithm_case(const fs::path& dir) {
    const Config cfg = parse(dir, with("/Simulation/algorithm", "bARNES-hUT"));
    CHECK(cfg.sim.simtype == SimType::BARNES_HUT);
    CHECK(cfg.sim.simtype_str == "Barnes-Hut");
    CHECK(parse(dir, with("/Simulation/algorithm", "all pairs")).sim.simtype
            == SimType::ALL_PAIRS);
    for (const SimType simtype : {SimType::ALL_PAIRS, SimType::BARNES_HUT}) {
        const std::string name(Config::Simulation::simtype_to_string(simtype));
        CHECK(parse(dir, with("/Simulation/algorithm", name)).sim.simtype == simtype);
    }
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
    json j = with_realism({"oblateness"});
    const Config::Simulation::Realism realism = parse(dir, j).sim.realism;
    CHECK(!realism.relativity && realism.oblateness && realism.extra_force_interval == 1);
    j["Bodies"] = json::object();
    CHECK(parse(dir, j).sim.realism.oblateness);
    j["Simulation"]["realism"]["relativity"] = true;
    CHECK(parse(dir, j).sim.realism.relativity);
    j["Simulation"]["realism"].update({{"relativity", false}, {"oblateness", false},
            {"fourth_order", true}, {"extra_force_interval", 1000}});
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
        json j = with_realism({std::string(name)});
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
    Options none;
    for (const auto& [key, value] : committed["Simulation"]["realism"].items()) {
        if (value.is_boolean()) {
            none.emplace(key, false);
        }
    }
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
    Realism bench = own;
    bench.oblateness = bench.fourth_order = true;
    bench.extra_force_interval = 4;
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
    for (const ColorMode mode : {ColorMode::WHITE, ColorMode::GROUPS, ColorMode::SPEED,
                 ColorMode::DOPPLER, ColorMode::DENSITY}) {
        const std::string name(Config::Graphics::color_mode_to_string(mode));
        CHECK(parse(dir, with("/Graphics/render/color_mode", name)).graphics.color_mode == mode);
    }
}

void test_trails_frame_case(const fs::path& dir) {
    const Config cfg = parse(dir, with("/Graphics/trails_frame", "fOLLOWED"));
    CHECK(cfg.graphics.trails_frame == TrailsFrame::FOLLOWED
            && cfg.graphics.trails_frame_str == "Followed");
    CHECK(parse(dir, with("/Graphics/trails_frame", "world")).graphics.trails_frame
            == TrailsFrame::WORLD);
    CHECK(Config::Graphics::trails_frame_to_string(TrailsFrame::WORLD) == "World"
            && Config::Graphics::trails_frame_to_string(TrailsFrame::FOLLOWED) == "Followed");
}

void test_projection_case(const fs::path& dir) {
    const Config cfg = parse(dir, with("/Graphics/camera/projection", "oRTHOGRAPHIC"));
    CHECK(cfg.graphics.camera.projection == Projection::ORTHOGRAPHIC);
    CHECK(cfg.graphics.camera.projection_str == "Orthographic");
    CHECK(parse(dir, with("/Graphics/camera/projection", "perspective")).graphics.camera.projection
            == Projection::PERSPECTIVE);
    using Camera = Config::Graphics::Camera;
    CHECK(Camera::projection_to_string(Projection::PERSPECTIVE) == "Perspective"
            && Camera::projection_to_string(Projection::ORTHOGRAPHIC) == "Orthographic");
}

// Checks that a range's ends are valid for the key, and the numbers next to them outside aren't
template <typename T>
void check_range(const fs::path& dir, const std::string& pointer, const Range<T>& range) {
    const auto next = [](T x, int step) {
        if constexpr (std::is_integral_v<T>) {
            return static_cast<T>(x + step);
        }
        else {
            return std::nextafter(x, step * std::numeric_limits<T>::infinity());
        }
    };
    for (const T valid : {range.first, range.second}) {
        check_errors(dir, [&] { parse(dir, with(pointer, valid)); }, {});
    }
    for (const T beyond : {next(range.first, -1), next(range.second, 1)}) {
        check_errors(dir, [&] { parse(dir, with(pointer, beyond)); },
                {fmt::format("{} {} not within allowed range [{}, {}]", full_name(pointer), beyond,
                        range.first, range.second)});
    }
}

void test_ranges(const fs::path& dir) {
    using namespace Constants::Simulation;
    using namespace Constants::Graphics;
    check_range(dir, "/Simulation/timestep", TIMESTEP_RANGE);
    check_range(dir, "/Simulation/theta", THETA_RANGE);
    check_range(dir, "/Simulation/threads", THREADS_RANGE);
    check_range(dir, "/Simulation/realism/extra_force_interval", EXTRA_FORCE_INTERVAL_RANGE);
    check_range(dir, "/Graphics/fps", FPS_RANGE);
    check_range(dir, "/Graphics/camera/distance_m", CAMERA_DISTANCE_RANGE);
    check_range(dir, "/Graphics/camera/yaw_deg", CAMERA_YAW_DEG_RANGE);
    check_range(dir, "/Graphics/camera/pitch_deg", CAMERA_PITCH_DEG_RANGE);
    check_range(dir, "/Graphics/camera/fov_deg", CAMERA_FOV_DEG_RANGE);
    check_range(dir, "/Graphics/panel_update_hz", PANEL_UPDATE_HZ_RANGE);
    check_range(dir, "/Graphics/render/exposure_ev", EXPOSURE_EV_RANGE);
    check_range(dir, "/Graphics/render/groups/G1-d/brightness", GROUP_BRIGHTNESS_RANGE);
    const auto [narrowest, widest] = WINDOW_WIDTH_RANGE;
    const auto [lowest, highest] = WINDOW_HEIGHT_RANGE;
    for (const auto& [size, valid] : {std::pair{json{narrowest, highest}, true},
                 {json{widest, lowest}, true}, {json{narrowest - 1, lowest}, false},
                 {json{widest + 1, lowest}, false}, {json{widest, lowest - 1}, false},
                 {json{widest, highest + 1}, false}}) {
        CHECK(errors(dir, [&] { parse(dir, with("/Graphics/resolution", size)); }).empty()
                == valid);
    }
}

void test_invalid(const fs::path& dir) {
    fmt::println("Invalid configs, the errors below are expected:");
    CHECK_THROWS(parse(dir, with("/IO/universe_infile", "missing.csv")));
    CHECK_THROWS(parse(dir, with("/IO/universe_outfile", "missing/output.csv")));
    CHECK_THROWS(parse(dir, with("/Simulation/algorithm", "Barnes Hut")));
    CHECK_THROWS(parse(dir, with("/Simulation/softening_factor", 0.01)));  // both softenings
    CHECK_THROWS(parse(dir, with("/Simulation/softening_length_m", -1.0)));
    CHECK_THROWS(parse(dir, with("/Simulation/realism/extra_force_interval", -1)));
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
    CHECK_THROWS(parse(dir, with("/Graphics/render/groups", json::array())));
    CHECK_THROWS(parse(dir, without("/Graphics/render/groups/G1-d/brightness")));
    CHECK_THROWS(parse(dir, with("/Graphics/render/color_mode", "Rainbow")));
    CHECK_THROWS(parse(dir, with("/Graphics/trails_frame", "Screen")));
    CHECK_THROWS(parse(dir, with("/Graphics/trails_fade_time_s", -0.1)));
    CHECK(parse(dir, with("/Graphics/trails_fade_time_s", 0)).graphics.trails_fade.count() == 0.0);
    for (const char* color :
            {"#12345", "red", "#gg0000", "#12345g", "1234567", "#1234567", "#-12345"}) {
        CHECK_THROWS(parse(dir, with("/Graphics/render/groups/G1-d/color", color)));
    }
    // A group's radius above 0, its albedo within its range
    CHECK_THROWS(parse(dir, with("/Graphics/render/groups/G1-d/radius_m", 0.0)));
    CHECK_THROWS(parse(dir, with("/Graphics/render/groups/G1-d/radius_m", -3.0)));
    CHECK_THROWS(parse(dir, with("/Graphics/render/groups/G1-d/albedo", -0.01)));
    CHECK_THROWS(parse(dir, with("/Graphics/render/groups/G1-d/albedo", 2.01)));
    CHECK(parse(dir, with("/Graphics/render/groups/G1-d/albedo", 0.0))
                    .graphics.group_styles.at("G1-d").albedo == 0.0);
    CHECK(parse(dir, with("/Graphics/render/groups/G1-d/radius_m", 1e-3))
                    .graphics.group_styles.at("G1-d").radius_m == 1e-3);
    // The cues: a reference radius above 0; the depth cue of configs generated before it was
    // fixed at 2 is ignored, whatever its value
    CHECK(parse(dir, with("/Graphics/render/depth_cue", 9.0)).graphics.reference_radius_m
            == committed["Graphics"]["render"]["reference_radius_m"]);
    CHECK_THROWS(parse(dir, with("/Graphics/render/reference_radius_m", 0.0)));
    CHECK_THROWS(parse(dir, with("/Graphics/render/reference_radius_m", -1.0)));
    // A number beyond a double's range, which the parser refuses, as JSON has no infinities
    std::string infinite = with("/Graphics/camera/target_m/1", 4321.0).dump(4);
    infinite.replace(infinite.find("4321.0"), 6, "1e400");
    CHECK_THROWS(parse_text(dir, infinite));
    json old = without("/Graphics/camera");  // which pixel_scale was before it
    old["Graphics"]["pixel_scale"] = 1e9;
    CHECK_THROWS(parse(dir, old));
}

// What is wrong with a body's data, its values or what its keys need of each other, and no more
void test_invalid_bodies(const fs::path& dir) {
    check_errors(dir, [&] { parse(dir, without("/Bodies")); }, {"Config::Bodies is missing"});
    check_errors(dir, [&] { parse(dir, with("/Bodies", json::array())); },
            {"Config::Bodies must be an object, not []"});
    // The errors about Jupiter, whose entry has every kind of data, with `changes` to it, of which
    // a null leaves a key out
    const auto check = [&dir](const json& changes, std::vector<std::string> expected) {
        json j = valid_config();
        j["Bodies"]["Jupiter"].merge_patch(changes);
        for (std::string& error : expected) {
            error.insert(0, "Config::Bodies `Jupiter`: ");
        }
        check_errors(dir, [&] { parse(dir, j); }, expected);
    };
    const std::string zonal_needs = "zonal needs radius_m and pole";
    const std::string tesseral_needs =
            "tesseral needs radius_m, pole, prime_meridian and spin_rate_rad_s";
    const std::string moment_needs =
            "moment_of_inertia needs radius_m and a spin_rate_rad_s above 0";

    check(R"({"radius_m": 0})"_json, {"radius_m 0 must be > 0"});
    check(R"({"radius_m": -7e7})"_json, {"radius_m -70000000 must be > 0"});
    check(R"({"radius_m": null})"_json,
            {zonal_needs, tesseral_needs, moment_needs, "love_number needs radius_m"});
    // J2 to J8, each below 1
    check(R"({"zonal": [0, 0, 0, 0, 0, 0, 0]})"_json, {});
    check(R"({"zonal": [0, 0, 0, 0, 0, 0, 0, 0]})"_json,
            {"zonal has 8 coefficients, more than J2 to J8"});
    check(R"({"zonal": [1e-3, 1.0]})"_json, {"zonal J3 = 1 must be below 1 in magnitude"});
    check(R"({"zonal": [-1.5]})"_json, {"zonal J2 = -1.5 must be below 1 in magnitude"});
    // n orders of degree n, to the 8th, pairs of coefficients that are each below 1
    json degrees = json::array();
    for (int n = 2; n <= 8; n++) {
        degrees.push_back(json(std::vector<std::array<double, 2>>(n, {0.0, 0.0})));
    }
    check({{"tesseral", degrees}}, {});
    degrees.push_back(json(std::vector<std::array<double, 2>>(9, {0.0, 0.0})));
    check({{"tesseral", degrees}}, {"tesseral has 8 degrees, more than 2 to 8"});
    check(R"({"tesseral": [[[0, 0], [0, 0]], [[0, 0], [0, 0]]]})"_json,
            {"tesseral degree 3 has 2 orders, not 3"});
    check(R"({"tesseral": [[[0, 0], [1, 0]]]})"_json,
            {"tesseral C22 = 1, S22 = 0 must be below 1 in magnitude"});
    check(R"({"tesseral": [[[0, -1], [0, 0]]]})"_json,
            {"tesseral C21 = 0, S21 = -1 must be below 1 in magnitude"});
    for (const char* tesseral : {"[[[0,0],[0]]]", "[[[0,0],[0,0,0]]]", "[[[0,0],0]]"}) {
        check({{"tesseral", json::parse(tesseral)}},
                {fmt::format("tesseral must be an array of arrays of [C, S] pairs, not {}",
                        tesseral)});
    }
    // The pole, and a prime meridian away from it
    check(R"({"pole": [0, 0, 0]})"_json, {"pole (0, 0, 0) is not a direction"});
    check(R"({"pole": [1, 2]})"_json, {"pole must be [x, y, z], not [1,2]"});
    check(R"({"pole": null})"_json,
            {zonal_needs, tesseral_needs, "spin_rate_rad_s needs pole",
                    "prime_meridian (1, 2, 0) needs a pole, and a direction away from it"});
    check(R"({"prime_meridian": [0, 0, 0]})"_json,
            {"prime_meridian (0, 0, 0) needs a pole, and a direction away from it"});
    check(R"({"prime_meridian": [3, 0, 4]})"_json,
            {"prime_meridian (3, 0, 4) needs a pole, and a direction away from it"});
    check(R"({"prime_meridian": [-3e-7, 0, -4.000001e-7]})"_json,
            {"prime_meridian (-3e-07, 0, -4.000001e-07) needs a pole, and a direction away from "
             "it"});
    check(R"({"prime_meridian": [3, 0, 4.00002]})"_json, {});
    check(R"({"prime_meridian": null})"_json, {tesseral_needs});
    // The spin, which a moment of inertia needs, and the tides
    check(R"({"spin_rate_rad_s": -1e-5})"_json, {"spin_rate_rad_s must be >= 0", moment_needs});
    check(R"({"spin_rate_rad_s": 0})"_json, {moment_needs});
    check(R"({"spin_rate_rad_s": 0, "moment_of_inertia": null})"_json, {});
    check(R"({"spin_rate_rad_s": null})"_json, {tesseral_needs, moment_needs});
    check(R"({"moment_of_inertia": 0})"_json, {"moment_of_inertia 0 must be > 0 and <= 1"});
    check(R"({"moment_of_inertia": 1.01})"_json, {"moment_of_inertia 1.01 must be > 0 and <= 1"});
    check(R"({"love_number": -0.1})"_json, {"love_number -0.1 must be >= 0 and <= 1.5"});
    check(R"({"love_number": 1.6})"_json, {"love_number 1.6 must be >= 0 and <= 1.5"});
    check(R"({"love_number": null})"_json, {"time_lag_s needs love_number"});
    check(R"({"time_lag_s": -1})"_json, {"time_lag_s must be >= 0"});
    check(R"({"albedo": -0.01})"_json, {"albedo -0.01 must be >= 0 and <= 2"});
    check(R"({"albedo": 2.01})"_json, {"albedo 2.01 must be >= 0 and <= 2"});
    check(R"({"moment_of_inertia": 1, "love_number": 1.5, "time_lag_s": 0, "albedo": 2})"_json, {});
    check(R"({"love_number": 0, "albedo": 0})"_json, {});
    // An albedo needs nothing else
    CHECK(parse(dir, with("/Bodies/Io/albedo", 0.63)).body_data.at("Io").albedo == 0.63);
}
}  // namespace


// test-config <scenarios/solar-system.json>
int main(int argc, const char* argv[]) {
    Log::verbosity = Log::Verbosity::WARNING;
    if (argc != 2) {
        fmt::println("Usage: {} <solar-system.json>", argv[0]);
        return 2;
    }
    committed = json::parse(std::ifstream(argv[1]));
    const TempDir dir;
    fs::create_directory(dir.path / "data");
    std::ofstream(dir.path / "data" / "universe.csv") << "id,mass,x,y,vel_x,vel_y\n"
                                                      << "sun,2e30,0,0,0,0\n";

    try {
        test_valid(dir.path);
        test_every_key(dir.path);
        test_switches(dir.path);
        test_all_errors(dir.path);
        test_numbers(dir.path);
        test_body_data(dir.path);
        test_paths(dir.path);
        test_algorithm_case(dir.path);
        test_realism(dir.path);
        test_realism_overrides(dir.path);
        test_color_mode_case(dir.path);
        test_trails_frame_case(dir.path);
        test_projection_case(dir.path);
        test_ranges(dir.path);
        test_invalid(dir.path);
        test_invalid_bodies(dir.path);
    }
    catch (const std::exception& e) {
        // A config that should load didn't: the committed one may lack a new key
        fmt::println("Error: {}", e.what());
        return 1;
    }
    return Check::result();
}
