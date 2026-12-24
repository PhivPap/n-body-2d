#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Config/Config.hpp"


// The scenarios that the hub offers: those the generator makes, and the configs in a folder
namespace Hub {
namespace fs = std::filesystem;

// A realism option that changes a scenario measurably, as its Scenario block offers it: one of
// Config::Simulation::Realism::OPTIONS, with what it costs and does there
struct RealismOffer {
    std::string option{};  // its name
    std::string label{};
    // With it alone, against without it, every step, on the reference PC; an option that refines
    // another (Option::needs): as much more of a step's time as it takes with that one
    double speed = 1.0;
    // The same when the extra forces are evaluated every few steps, which evaluates the 1PN terms
    // twice (the speed if the block gives none)
    double interval_speed = speed;
    std::string effect{};
    // Why setting it unlike the config may not do what it says: its bodies were built for the
    // config's options
    std::string caveat{};
};

// An interval of the extra forces that a scenario offers, with what it does there
struct IntervalOffer {
    uint32_t interval = 1;
    std::string effect{};
};

// A config's Scenario block, which the generator writes and the simulator ignores
struct ScenarioInfo {
    std::string name{};
    std::string description{};
    std::vector<std::string> tips{};
    std::optional<uint64_t> bodies{};
    std::optional<uint64_t> massive_bodies{};  // those with a mass
    std::optional<double> timestep_max_s{};  // none if nothing limits it
    std::string timestep_limited_by{};
    // On the PC the generator's estimates are for, at the config's timestep
    std::optional<double> expected_steps_per_s{};
    std::optional<double> simulated_s_per_s{};
    // When it starts, for a scenario with a real date: "epoch", "YYYY-MM-DDTHH:MM:SS" in TDB
    std::optional<std::chrono::sys_seconds> epoch{};
    // Its "realism": the options that change it measurably, but those this build doesn't know,
    // and the extra forces' intervals, by increasing interval
    std::vector<RealismOffer> realism{};
    std::vector<IntervalOffer> intervals{};
};

// A run's speed with the `realism` options against the plain simulation's, from the speeds that
// `offers` give the options alone: their extra forces add their time to a step's, every
// `extra_force_interval` steps (at their interval speeds if above 1), and an integrator that
// isn't an extra force multiplies a step's time by its force evaluations, the extra forces' too
// every step. Options that aren't offered, or don't act, count as free.
double realism_speed(std::span<const RealismOffer> offers,
        const Config::Simulation::Realism& realism);

// A date and time "YYYY-MM-DDTHH:MM:SS", of a year 1 to 9999 (TDB, uniform days); nullopt if it
// isn't one
std::optional<std::chrono::sys_seconds> parse_epoch(std::string_view text);

// The Scenario block of a config: nullopt if it has none, or can't be read
std::optional<ScenarioInfo> read_scenario_info(const fs::path& config_path);

// A scenario that the generator makes
struct GeneratorEntry {
    std::string name{};
    std::string group{};
    std::string summary{};
};

// The scenarios in the generator's `--list --json` output. Throws std::runtime_error if it isn't
// such a list, or a name isn't a plain file name.
std::vector<GeneratorEntry> parse_generator_list(std::string_view json);

struct Entry {
    enum class Status { READY, NOT_GENERATED, BROKEN };

    std::string name{};     // its config's file name, without ".json"
    std::string group{};    // the generator's, empty for a config that it doesn't make
    std::string summary{};  // the generator's
    Status status = Status::NOT_GENERATED;
    std::string error{};    // why it is broken
    fs::path config{};
    // From a config that can be read: what the hub shows of it
    std::optional<ScenarioInfo> info{};
    std::string algorithm{};
    std::optional<double> theta{};
    std::optional<double> timestep_s{};
    std::optional<double> softening_length_m{};
    std::optional<double> softening_factor{};
    std::optional<Config::Simulation::Realism> realism{};  // its own options
    fs::path csv{};  // its bodies
    uintmax_t csv_bytes = 0;
};

// As Config matches algorithms: in any letter case
bool is_algorithm(std::string_view algorithm, Config::Simulation::SimType simtype);

// What an entry runs on, as the hub says it: its algorithm, a tree's with its theta, and the GPU's
// as "Barnes-Hut GPU (direct)", the config panel's words, where it will sum the pulls directly
// and theta does nothing: at most GPU_DIRECT_MASSIVE_MAX of the scenario's bodies have a mass
std::string algorithm_text(const Entry& entry);

// The generator's scenarios in its order, ready if their config is in `folder` with its bodies,
// then the folder's other configs, by name, but not what runs write there (.bodies.json). The
// configs aren't validated: running them does that.
std::vector<Entry> build_catalogue(const fs::path& folder,
        std::span<const GeneratorEntry> generator);
}  // namespace Hub
