#include <algorithm>
#include <chrono>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "Check.hpp"
#include "Constants/Constants.hpp"
#include "Hub/Catalogue.hpp"
#include "Hub/Subprocess.hpp"
#include "TempDir.hpp"

using Hub::Entry;
namespace fs = std::filesystem;


namespace {
void write(const fs::path& path, const std::string& text) {
    std::ofstream(path) << text;
}

// A config of the bodies in `csv`, with `scenario` as its Scenario block if not empty, and
// `realism` as its realism options if not empty
std::string config(const std::string& csv, const std::string& scenario = "",
        const std::string& realism = "") {
    return R"({"IO": {"universe_infile": ")" + csv + R"(", "universe_outfile": "output.csv"},
            "Simulation": {"algorithm": "Barnes-Hut GPU", "timestep": 60, "theta": 0.3,
            "softening_length_m": 1000)"
           + (realism.empty() ? "" : R"(, "realism": )" + realism) + "}"
           + (scenario.empty() ? "" : R"(, "Scenario": )" + scenario) + "}";
}

const std::string SCENARIO = R"({"name": "alpha", "description": "Two stars.",
        "bodies": 2, "timestep_max_s": 91.88, "timestep_limited_by": "Phobos around Mars",
        "expected_iterations_per_s": 1020000.0, "simulated_seconds_per_second": 1.24e7,
        "tips": ["Press F.", "Zoom in."], "epoch": "1976-10-23T00:00:00"})";

void test_catalogue() {
    const TempDir dir;
    write(dir.path / "alpha.json", config("alpha.csv", SCENARIO));
    write(dir.path / "alpha.csv", "id,mass,x,y,vel_x,vel_y\n");
    write(dir.path / "beta.json", config("beta.csv"));  // its CSV is missing
    write(dir.path / "zeta.json", config("zeta.csv"));
    write(dir.path / "zeta.csv", "id,mass,x,y,vel_x,vel_y\nA,1,0,0,0,0\n");
    write(dir.path / "bad.json", "{\"IO\": ");
    write(dir.path / "abs.json", config((dir.path / "alpha.csv").string()));
    write(dir.path / "notes.txt", "not a config");
    write(dir.path / "output.bodies.json", "{\"Mars\": {}}");  // a run's, next to its output.csv
    const std::vector<Hub::GeneratorEntry> generator = {{"alpha", "systems", "Two stars"},
            {"beta", "systems", "B"}, {"gamma", "disks", "C"}};
    const std::vector<Entry> entries = Hub::build_catalogue(dir.path, generator);
    CHECK(entries.size() == 6);
    if (entries.size() != 6) {
        return;
    }
    // The generator's in its order, then the others by name
    const std::vector<std::string> names = {"alpha", "beta", "gamma", "abs", "bad", "zeta"};
    for (size_t i = 0; i < names.size(); i++) {
        CHECK(entries[i].name == names[i]);
    }
    const Entry& alpha = entries[0];
    CHECK(alpha.status == Entry::Status::READY);
    CHECK(alpha.group == "systems" && alpha.summary == "Two stars");
    CHECK(alpha.config == dir.path / "alpha.json");
    CHECK(alpha.csv == dir.path / "alpha.csv" && alpha.csv_bytes == 24);
    CHECK(alpha.algorithm == "Barnes-Hut GPU" && alpha.theta == 0.3 && alpha.timestep_s == 60.0);
    CHECK(alpha.softening_length_m == 1000.0 && !alpha.softening_factor);
    CHECK(alpha.info && alpha.info->description == "Two stars." && alpha.info->bodies == 2u);
    CHECK(entries[1].status == Entry::Status::BROKEN && !entries[1].error.empty());
    CHECK(entries[2].status == Entry::Status::NOT_GENERATED && entries[2].group == "disks");
    CHECK(entries[3].status == Entry::Status::READY && entries[3].group.empty());  // absolute
    CHECK(entries[4].status == Entry::Status::BROKEN && !entries[4].error.empty());
    CHECK(entries[5].status == Entry::Status::READY && !entries[5].info);
    CHECK(entries[5].csv_bytes == 36);

    // Without the generator, or the folder
    CHECK(Hub::build_catalogue(dir.path, {}).size() == 5);
    CHECK(Hub::build_catalogue(dir.path / "missing", generator).size() == 3);
}

// The config's own realism options, if it has them all
void test_config_realism() {
    const TempDir dir;
    write(dir.path / "a.csv", "id,mass,x,y,vel_x,vel_y\n");
    const std::vector<std::pair<std::string, std::string>> configs = {
            {"on", R"({"relativity": true, "all_pairs_relativity": false, "oblateness": false,
                    "precessing_poles": false, "tesseral": true, "tides": false,
                    "fourth_order": true, "extra_force_interval": 16})"},
            {"off", R"({"relativity": false, "all_pairs_relativity": false, "oblateness": false,
                    "precessing_poles": false, "tesseral": false, "tides": false,
                    "fourth_order": false, "extra_force_interval": 1})"},
            {"partial", R"({"relativity": true, "oblateness": false, "extra_force_interval": 1})"},
            {"older", R"({"relativity": true, "all_pairs_relativity": false, "oblateness": false,
                    "fourth_order": false, "extra_force_interval": 1})"},
            {"string", R"({"relativity": "yes", "all_pairs_relativity": false,
                    "oblateness": false, "precessing_poles": false, "tesseral": false,
                    "tides": false, "fourth_order": false, "extra_force_interval": 1})"},
            {"zero", R"({"relativity": true, "all_pairs_relativity": false, "oblateness": false,
                    "precessing_poles": false, "tesseral": false, "tides": false,
                    "fourth_order": false, "extra_force_interval": 0})"},
            {"none", ""}};
    for (const auto& [name, realism] : configs) {
        write(dir.path / (name + ".json"), config("a.csv", "", realism));
    }
    const std::vector<Entry> entries = Hub::build_catalogue(dir.path, {});
    CHECK(entries.size() == configs.size());
    const auto realism = [&entries](const std::string& name) {
        const auto entry = std::ranges::find(entries, name, &Entry::name);
        return entry != entries.end() ? entry->realism : std::nullopt;
    };
    CHECK(realism("on") && realism("on")->relativity && !realism("on")->oblateness);
    CHECK(realism("on") && realism("on")->fourth_order && !realism("on")->all_pairs_relativity);
    CHECK(realism("on") && realism("on")->tesseral && !realism("on")->tides);
    CHECK(realism("on") && realism("on")->extra_force_interval == 16);
    CHECK(realism("off") && !realism("off")->relativity && !realism("off")->oblateness);
    CHECK(realism("off") && !realism("off")->fourth_order);
    CHECK(realism("off") && realism("off")->extra_force_interval == 1);
    for (const char* name : {"partial", "older", "string", "zero", "none"}) {
        CHECK(!realism(name));
    }
}

// The options a scenario offers and the intervals, as far as this build can use them
void test_scenario_realism() {
    const TempDir dir;
    write(dir.path / "offers.json", config("a.csv", R"({"name": "o", "realism": {
            "options": [
                {"name": "relativity", "label": "General relativity", "speed": 0.87,
                    "interval_speed": 0.8, "effect": "Mercury turns."},
                {"name": "tide", "label": "Tide", "speed": 0.5, "effect": "Unknown here."},
                {"name": "oblateness", "speed": 0.46, "interval_speed": 0,
                    "effect": "Moons precess.", "caveat": "Built without it."},
                {"name": "relativity", "speed": 0.1, "effect": "Again."},
                {"name": "oblateness", "speed": 0, "effect": "Free?"},
                {"label": "No name", "speed": 0.5}, 7],
            "intervals": [{"interval": 16, "effect": "Within 1 km."},
                {"interval": 1, "effect": ""}, {"interval": 4, "effect": "Within 0.1 km."},
                {"interval": 0}, {"interval": 1001}, {"interval": -4}, {"interval": 2.5},
                {"interval": 4, "effect": "Again."}, {"effect": "No interval."}, "8"]}})"));
    const auto info = Hub::read_scenario_info(dir.path / "offers.json");
    CHECK(info.has_value());
    if (!info) {
        return;
    }
    CHECK(info->realism.size() == 2);
    if (info->realism.size() == 2) {
        const Hub::RealismOffer& relativity = info->realism[0];
        CHECK(relativity.option == "relativity" && relativity.label == "General relativity");
        CHECK(relativity.speed == 0.87 && relativity.effect == "Mercury turns.");
        CHECK(relativity.interval_speed == 0.8);
        CHECK(relativity.caveat.empty());
        const Hub::RealismOffer& oblateness = info->realism[1];
        CHECK(oblateness.option == "oblateness" && oblateness.label == "oblateness");
        CHECK(oblateness.speed == 0.46 && oblateness.caveat == "Built without it.");
        CHECK(oblateness.interval_speed == 0.46);  // its speed: none valid given
    }
    CHECK(info->intervals.size() == 3);
    if (info->intervals.size() == 3) {
        CHECK(info->intervals[0].interval == 1 && info->intervals[0].effect.empty());
        CHECK(info->intervals[1].interval == 4 && info->intervals[1].effect == "Within 0.1 km.");
        CHECK(info->intervals[2].interval == 16 && info->intervals[2].effect == "Within 1 km.");
    }
    // Without a realism block, or with one that isn't an object
    write(dir.path / "null.json", config("a.csv", R"({"name": "n", "realism": null})"));
    const auto null = Hub::read_scenario_info(dir.path / "null.json");
    CHECK(null && null->realism.empty() && null->intervals.empty());
    write(dir.path / "plain.json", config("a.csv", SCENARIO));
    const auto without = Hub::read_scenario_info(dir.path / "plain.json");
    CHECK(without && without->realism.empty() && without->intervals.empty());
}

// The extra forces add their time to a step's, every interval steps, and the integrator multiplies
// it
void test_realism_speed() {
    using Realism = Config::Simulation::Realism;
    const std::vector<Hub::RealismOffer> offers = {{.option = "relativity", .speed = 0.87},
            {.option = "oblateness", .speed = 0.46}};
    const auto speed = [&offers](bool relativity, bool oblateness, uint32_t interval) {
        return Hub::realism_speed(offers, Realism{.relativity = relativity,
                .all_pairs_relativity = false, .oblateness = oblateness,
                .precessing_poles = false, .tesseral = false, .tides = false,
                .fourth_order = false, .extra_force_interval = interval});
    };
    CHECK(speed(false, false, 1) == 1.0 && speed(false, false, 16) == 1.0);
    CHECK_NEAR(speed(true, false, 1), 0.87, 1e-15);
    CHECK_NEAR(speed(false, true, 1), 0.46, 1e-15);
    CHECK_NEAR(speed(true, true, 1), 1.0 / (1.0 / 0.87 + 1.0 / 0.46 - 1.0), 1e-15);
    CHECK_NEAR(speed(true, true, 16), 1.0 / (1.0 + (1.0 / 0.87 + 1.0 / 0.46 - 2.0) / 16), 1e-15);
    // As measured (bench, the Solar System on All Pairs): both 0.43 (the ratios' product would
    // make 0.40), every 4 steps 0.75, every 16 steps 0.92
    CHECK_NEAR(speed(true, true, 1), 0.43, 0.01);
    CHECK_NEAR(speed(true, true, 4), 0.75, 0.01);
    CHECK_NEAR(speed(true, true, 16), 0.92, 0.01);
    // An option that isn't offered counts as free
    CHECK(Hub::realism_speed({offers.begin(), 1}, Realism{.relativity = false,
                  .all_pairs_relativity = false, .oblateness = true, .precessing_poles = false,
                  .tesseral = false, .tides = false, .fourth_order = false,
                  .extra_force_interval = 1}) == 1.0);
    CHECK(Hub::realism_speed({}, Realism{.relativity = true, .all_pairs_relativity = false,
                  .oblateness = true, .precessing_poles = false, .tesseral = false,
                  .tides = false, .fourth_order = false, .extra_force_interval = 1}) == 1.0);

    // The fourth-order integrator multiplies a step's time by its force evaluations, the extra
    // forces' too every step, and relativity between all pairs adds its time to relativity's, with
    // which alone it acts
    const std::vector<Hub::RealismOffer> more = {{.option = "relativity", .speed = 0.87},
            {.option = "all_pairs_relativity", .speed = 0.25},
            {.option = "oblateness", .speed = 0.46}, {.option = "fourth_order", .speed = 0.34}};
    const auto with = [&more](bool relativity, bool all_pairs, bool oblateness, bool fourth,
            uint32_t interval) {
        return Hub::realism_speed(more, Realism{.relativity = relativity,
                .all_pairs_relativity = all_pairs, .oblateness = oblateness,
                .precessing_poles = false, .tesseral = false, .tides = false,
                .fourth_order = fourth, .extra_force_interval = interval});
    };
    CHECK_NEAR(with(false, false, false, true, 1), 0.34, 1e-15);
    CHECK_NEAR(with(false, false, false, true, 16), 0.34, 1e-15);
    CHECK_NEAR(with(false, false, true, true, 1), 0.34 * 0.46, 1e-15);
    CHECK_NEAR(with(false, false, true, true, 16), 1.0 / (1.0 / 0.34 + (1.0 / 0.46 - 1.0) / 16),
            1e-15);
    CHECK(with(false, true, false, false, 1) == 1.0);
    CHECK_NEAR(with(true, true, false, false, 1), 1.0 / (1.0 / 0.87 + 1.0 / 0.25 - 1.0), 1e-15);
    CHECK_NEAR(with(true, true, true, true, 4),
            1.0 / (1.0 / 0.34 + (1.0 / 0.87 + 1.0 / 0.25 + 1.0 / 0.46 - 3.0) / 4), 1e-15);

    // Every few steps, the options' interval speeds (the 1PN terms evaluated twice): as measured
    // (the app, the Solar System on All Pairs), relativity with all pairs every 4 and 16 steps
    // 0.436 and 0.756, with oblateness 0.745 and 0.919
    const std::vector<Hub::RealismOffer> measured = {
            {.option = "relativity", .speed = 0.87, .interval_speed = 0.80},
            {.option = "all_pairs_relativity", .speed = 0.25, .interval_speed = 0.17},
            {.option = "oblateness", .speed = 0.46}};
    const auto at = [&measured](bool all_pairs, bool oblateness, uint32_t interval) {
        return Hub::realism_speed(measured, Realism{.relativity = true,
                .all_pairs_relativity = all_pairs, .oblateness = oblateness,
                .precessing_poles = false, .tesseral = false, .tides = false,
                .fourth_order = false, .extra_force_interval = interval});
    };
    CHECK(measured[2].interval_speed == 0.46);
    CHECK_NEAR(at(true, false, 1), 1.0 / (1.0 / 0.87 + 1.0 / 0.25 - 1.0), 1e-15);
    CHECK_NEAR(at(true, false, 4), 1.0 / (1.0 + (1.0 / 0.80 + 1.0 / 0.17 - 2.0) / 4), 1e-15);
    CHECK_NEAR(at(true, false, 4), 0.436, 0.01);
    CHECK_NEAR(at(true, false, 16), 0.756, 0.01);
    CHECK_NEAR(at(false, true, 4), 0.745, 0.01);
    CHECK_NEAR(at(false, true, 16), 0.919, 0.01);

    // Precessing poles add the spins' torques to the extra forces' pass, every interval steps,
    // with oblateness alone, and the tesseral harmonics and tides their pulls: as measured (bench,
    // the Solar System), with relativity and oblateness, 0.250 for the model's 0.263
    const std::vector<Hub::RealismOffer> figures = {{.option = "relativity", .speed = 0.87},
            {.option = "oblateness", .speed = 0.50}, {.option = "precessing_poles", .speed = 0.90},
            {.option = "tesseral", .speed = 0.45}, {.option = "tides", .speed = 0.76}};
    const auto with_figures = [&figures](bool oblateness, bool precessing, bool more,
            uint32_t interval) {
        return Hub::realism_speed(figures, Realism{.relativity = more,
                .all_pairs_relativity = false, .oblateness = oblateness,
                .precessing_poles = precessing, .tesseral = more, .tides = more,
                .fourth_order = false, .extra_force_interval = interval});
    };
    CHECK_NEAR(with_figures(true, true, false, 1), 1.0 / (1.0 / 0.50 + 1.0 / 0.90 - 1.0), 1e-15);
    CHECK_NEAR(with_figures(true, true, false, 16),
            1.0 / (1.0 + (1.0 / 0.50 + 1.0 / 0.90 - 2.0) / 16), 1e-15);
    CHECK(with_figures(false, true, false, 1) == 1.0);
    CHECK_NEAR(with_figures(true, true, true, 1), 0.25, 0.02);
}

void test_generator_list() {
    const auto entries = Hub::parse_generator_list(
            R"([{"name": "solar-system", "group": "systems", "summary": "The Sun – and moons"},
                {"name": "galaxy-spiral", "group": "galactic", "summary": "A disk"}])");
    CHECK(entries.size() == 2);
    if (entries.size() == 2) {
        CHECK(entries[0].name == "solar-system" && entries[0].group == "systems");
        CHECK(entries[0].summary == "The Sun – and moons");
        CHECK(entries[1].name == "galaxy-spiral" && entries[1].group == "galactic");
    }
    CHECK(Hub::parse_generator_list("[]").empty());
    CHECK_THROWS(Hub::parse_generator_list(""));
    CHECK_THROWS(Hub::parse_generator_list("Traceback (most recent call last):"));
    CHECK_THROWS(Hub::parse_generator_list(R"({"name": "a", "group": "b", "summary": "c"})"));
    CHECK_THROWS(Hub::parse_generator_list(R"([{"name": "a", "group": "b"}])"));
    CHECK_THROWS(Hub::parse_generator_list(R"([{"name": 1, "group": "b", "summary": "c"}])"));
    CHECK_THROWS(Hub::parse_generator_list(R"([{"name": "../a", "group": "b", "summary": ""}])"));
    CHECK_THROWS(Hub::parse_generator_list(R"([{"name": "", "group": "b", "summary": ""}])"));
}

void test_scenario_info() {
    const TempDir dir;
    write(dir.path / "with.json", config("a.csv", SCENARIO));
    write(dir.path / "without.json", config("a.csv"));
    write(dir.path / "unlimited.json", config("a.csv",
            R"({"name": "u", "timestep_max_s": null, "tips": [1, "Tip"], "epoch": null})"));
    const auto info = Hub::read_scenario_info(dir.path / "with.json");
    CHECK(info.has_value());
    if (info) {
        CHECK(info->name == "alpha" && info->description == "Two stars.");
        CHECK(info->tips == std::vector<std::string>({"Press F.", "Zoom in."}));
        CHECK(info->bodies == 2u && info->timestep_max_s == 91.88);
        CHECK(info->timestep_limited_by == "Phobos around Mars");
        CHECK(info->expected_steps_per_s == 1020000.0 && info->simulated_s_per_s == 1.24e7);
        using namespace std::chrono;
        CHECK(info->epoch == sys_days(1976y / October / 23));
    }
    CHECK(!Hub::read_scenario_info(dir.path / "without.json"));
    CHECK(!Hub::read_scenario_info(dir.path / "missing.json"));
    const auto unlimited = Hub::read_scenario_info(dir.path / "unlimited.json");
    CHECK(unlimited && !unlimited->timestep_max_s && !unlimited->bodies && !unlimited->epoch);
    CHECK(unlimited && unlimited->tips == std::vector<std::string>({"Tip"}));
    // The bodies with a mass: a count, or none
    CHECK(info && !info->massive_bodies);
    write(dir.path / "massive.json", config("a.csv", R"({"bodies": 9, "massive_bodies": 2})"));
    write(dir.path / "massless.json", config("a.csv", R"({"bodies": 9, "massive_bodies": 0})"));
    write(dir.path / "text.json", config("a.csv", R"({"bodies": 9, "massive_bodies": "2"})"));
    write(dir.path / "negative.json", config("a.csv", R"({"bodies": 9, "massive_bodies": -2})"));
    CHECK(Hub::read_scenario_info(dir.path / "massive.json")->massive_bodies == 2u);
    CHECK(Hub::read_scenario_info(dir.path / "massless.json")->massive_bodies == 0u);
    CHECK(!Hub::read_scenario_info(dir.path / "text.json")->massive_bodies);
    CHECK(!Hub::read_scenario_info(dir.path / "negative.json")->massive_bodies);
}

// What the hub says an entry runs on: a tree's theta, but not where the GPU sums the pulls
// directly, which the scenario's bodies with a mass decide
void test_algorithm_text() {
    using SimType = Config::Simulation::SimType;
    CHECK(Hub::is_algorithm("Barnes-Hut GPU", SimType::BARNES_HUT_GPU));
    CHECK(Hub::is_algorithm("barnes-hut gpu", SimType::BARNES_HUT_GPU));
    CHECK(Hub::is_algorithm("ALL PAIRS", SimType::ALL_PAIRS));
    CHECK(!Hub::is_algorithm("Barnes-Hut", SimType::BARNES_HUT_GPU));
    CHECK(!Hub::is_algorithm("Barnes-Hut GPU", SimType::BARNES_HUT));
    CHECK(!Hub::is_algorithm("", SimType::ALL_PAIRS));

    const auto entry = [](const std::string& algorithm, std::optional<uint64_t> massive) {
        Entry entry{.algorithm = algorithm, .theta = 0.6};
        if (massive) {
            entry.info = Hub::ScenarioInfo{.bodies = 1'000'000, .massive_bodies = massive};
        }
        return entry;
    };
    const uint64_t limit = Constants::Simulation::GPU_DIRECT_MASSIVE_MAX;
    CHECK(Hub::algorithm_text(entry("Barnes-Hut GPU", 44)) == "Barnes-Hut GPU (direct)");
    CHECK(Hub::algorithm_text(entry("Barnes-Hut GPU", 0)) == "Barnes-Hut GPU (direct)");
    CHECK(Hub::algorithm_text(entry("Barnes-Hut GPU", limit)) == "Barnes-Hut GPU (direct)");
    CHECK(Hub::algorithm_text(entry("Barnes-Hut GPU", limit + 1)) == "Barnes-Hut GPU, theta 0.6");
    CHECK(Hub::algorithm_text(entry("barnes-hut gpu", 44)) == "barnes-hut gpu (direct)");
    // A config without the count, as before
    CHECK(Hub::algorithm_text(entry("Barnes-Hut GPU", std::nullopt))
            == "Barnes-Hut GPU, theta 0.6");
    Entry scenario = entry("Barnes-Hut GPU", 44);
    scenario.info->massive_bodies.reset();
    CHECK(Hub::algorithm_text(scenario) == "Barnes-Hut GPU, theta 0.6");
    // The CPU's tree always walks, and All Pairs has no theta
    CHECK(Hub::algorithm_text(entry("Barnes-Hut", 44)) == "Barnes-Hut, theta 0.6");
    CHECK(Hub::algorithm_text(entry("All Pairs", 44)) == "All Pairs");
    Entry bare{.algorithm = "Barnes-Hut GPU"};
    CHECK(Hub::algorithm_text(bare) == "Barnes-Hut GPU");
}

// Epochs: dates and times of years 1 to 9999, nothing else
void test_epoch() {
    using namespace std::chrono;
    CHECK(Hub::parse_epoch("2000-01-01T12:00:00") == sys_days(2000y / January / 1) + 12h);
    CHECK(Hub::parse_epoch("2010-01-01T00:00:00") == sys_days(2010y / January / 1));
    CHECK(Hub::parse_epoch("2024-02-29T23:59:59") == sys_days(2024y / February / 29) + 86'399s);
    CHECK(Hub::parse_epoch("0001-01-01T00:00:00") == sys_days(1y / January / 1));
    for (const char* text : {"2023-02-29T00:00:00", "2000-13-01T00:00:00", "2000-00-10T00:00:00",
                 "0000-01-01T00:00:00", "2000-01-01T24:00:00", "2000-01-01T12:60:00",
                 "2000-01-01T12:00:60", "2000-01-01 12:00:00", "2000-01-01T12:00",
                 "2000-1-01T12:00:00", "2000-01-01T12:00:00Z", "+200-01-01T12:00:00", ""}) {
        CHECK(!Hub::parse_epoch(text));
    }
}

// Polls `process` until it finished, for at most `timeout`
std::vector<std::string> run_out(Hub::Subprocess& process, std::chrono::milliseconds timeout) {
    using namespace std::chrono_literals;
    std::vector<std::string> lines;
    const auto start = std::chrono::steady_clock::now();
    while (!process.finished() && std::chrono::steady_clock::now() - start < timeout) {
        for (std::string& line : process.poll()) {
            lines.push_back(std::move(line));
        }
        std::this_thread::sleep_for(5ms);
    }
    for (std::string& line : process.poll()) {
        lines.push_back(std::move(line));
    }
    return lines;
}

void test_subprocess() {
    using namespace std::chrono_literals;
    {
        // Both outputs, in order, and the exit code
        Hub::Subprocess process({"/bin/sh", "-c", "echo a; echo b >&2; printf c; exit 3"});
        const std::vector<std::string> lines = run_out(process, 5s);
        CHECK(process.finished());
        CHECK(lines == std::vector<std::string>({"a", "b", "c"}));
        CHECK(process.exit_code() == 3);
    }
    {
        // Found in PATH
        Hub::Subprocess process({"sh", "-c", "exit 0"});
        run_out(process, 5s);
        CHECK(process.exit_code() == 0);
    }
    {
        // Terminated promptly
        Hub::Subprocess process({"sleep", "30"});
        CHECK(process.running() && !process.exit_code());
        const auto start = std::chrono::steady_clock::now();
        process.terminate();
        CHECK(std::chrono::steady_clock::now() - start < 2s);
        CHECK(!process.running() && process.exit_code() == 128 + 15);  // SIGTERM
    }
    {
        // The destructor terminates it
        const auto start = std::chrono::steady_clock::now();
        { Hub::Subprocess process({"sleep", "30"}); }
        CHECK(std::chrono::steady_clock::now() - start < 2s);
    }
    CHECK_THROWS(Hub::Subprocess({"n-body-no-such-program"}));
}
}  // namespace


int main() {
    test_catalogue();
    test_generator_list();
    test_scenario_info();
    test_algorithm_text();
    test_config_realism();
    test_scenario_realism();
    test_realism_speed();
    test_epoch();
    test_subprocess();
    return Check::result();
}
