#include "Hub/Catalogue.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <system_error>

#include "Constants/Constants.hpp"
#include "fmt/format.h"
#include "fmt/std.h"
#include "nlohmann/json.hpp"

using json = nlohmann::json;


namespace Hub {
namespace {
std::optional<double> number(const json& object, const char* key) {
    const auto it = object.find(key);
    return it != object.end() && it->is_number() ? std::optional(it->get<double>()) : std::nullopt;
}

std::string text(const json& object, const char* key) {
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

// An exception's message, without nlohmann::json's "[json.exception.parse_error.101] "
std::string message(const std::exception& e) {
    const std::string_view what = e.what();
    const size_t prefix_end = what.starts_with("[json.exception.") ? what.find("] ") : what.npos;
    return std::string(prefix_end == what.npos ? what : what.substr(prefix_end + 2));
}

json read_json(const fs::path& path) {
    std::ifstream file(path);
    if (!file) {
        throw std::runtime_error(fmt::format("Can't open {}", path.filename()));
    }
    return json::parse(file);
}

// The number of `digits` digits at `text[start]`, or -1
int digits_at(std::string_view text, size_t start, size_t digits) {
    int value = 0;
    for (size_t i = start; i < start + digits; i++) {
        if (i >= text.size() || text[i] < '0' || text[i] > '9') {
            return -1;
        }
        value = 10 * value + (text[i] - '0');
    }
    return value;
}

bool in_interval_range(uint64_t interval) {
    const auto [lowest, highest] = Constants::Simulation::EXTRA_FORCE_INTERVAL_RANGE;
    return interval >= lowest && interval <= highest;
}

// The block's realism options that this build knows, each once, and its intervals in the
// simulator's range, by increasing interval. What can't be read is left out.
void read_realism(const json& block, ScenarioInfo& info) {
    const auto realism = block.find("realism");
    if (realism == block.end() || !realism->is_object()) {
        return;
    }
    if (const auto options = realism->find("options");
            options != realism->end() && options->is_array()) {
        for (const json& item : *options) {
            const std::string name = item.is_object() ? text(item, "name") : std::string();
            const std::optional<double> speed = item.is_object() ? number(item, "speed")
                                                                 : std::nullopt;
            if (!Config::Simulation::Realism::option(name) || !(speed > 0.0)
                    || std::ranges::find(info.realism, name, &RealismOffer::option)
                               != info.realism.end()) {
                continue;
            }
            const std::string label = text(item, "label");
            const std::optional<double> interval_speed = number(item, "interval_speed");
            info.realism.push_back({.option = name, .label = label.empty() ? name : label,
                    .speed = *speed,
                    .interval_speed = interval_speed > 0.0 ? *interval_speed : *speed,
                    .effect = text(item, "effect"), .caveat = text(item, "caveat")});
        }
    }
    if (const auto intervals = realism->find("intervals");
            intervals != realism->end() && intervals->is_array()) {
        for (const json& item : *intervals) {
            const auto interval = item.is_object() ? item.find("interval") : item.end();
            if (interval == item.end() || !interval->is_number_unsigned()
                    || !in_interval_range(interval->get<uint64_t>())
                    || std::ranges::find(info.intervals, interval->get<uint32_t>(),
                               &IntervalOffer::interval)
                               != info.intervals.end()) {
                continue;
            }
            info.intervals.push_back(
                    {.interval = interval->get<uint32_t>(), .effect = text(item, "effect")});
        }
        std::ranges::sort(info.intervals, {}, &IntervalOffer::interval);
    }
}

// A config's realism options, if it has them all
std::optional<Config::Simulation::Realism> config_realism(const json& sim) {
    const auto block = sim.find("realism");
    if (block == sim.end() || !block->is_object()) {
        return std::nullopt;
    }
    const auto interval = block->find("extra_force_interval");
    if (interval == block->end() || !interval->is_number_unsigned()
            || !in_interval_range(interval->get<uint64_t>())) {
        return std::nullopt;
    }
    Config::Simulation::Realism realism{.relativity = false, .all_pairs_relativity = false,
            .oblateness = false, .precessing_poles = false, .tesseral = false, .tides = false,
            .fourth_order = false, .extra_force_interval = interval->get<uint32_t>()};
    for (const Config::Simulation::Realism::Option& option : Config::Simulation::Realism::OPTIONS) {
        const auto value = block->find(std::string(option.name));
        if (value == block->end() || !value->is_boolean()) {
            return std::nullopt;
        }
        realism.*option.on = value->get<bool>();
    }
    return realism;
}

std::optional<ScenarioInfo> scenario_info(const json& config) {
    const auto block = config.find("Scenario");
    if (block == config.end() || !block->is_object()) {
        return std::nullopt;
    }
    ScenarioInfo info{.name = text(*block, "name"),
            .description = text(*block, "description"),
            .timestep_max_s = number(*block, "timestep_max_s"),
            .timestep_limited_by = text(*block, "timestep_limited_by"),
            .expected_steps_per_s = number(*block, "expected_iterations_per_s"),
            .simulated_s_per_s = number(*block, "simulated_seconds_per_second")};
    if (const auto tips = block->find("tips"); tips != block->end() && tips->is_array()) {
        for (const json& tip : *tips) {
            if (tip.is_string()) {
                info.tips.push_back(tip.get<std::string>());
            }
        }
    }
    if (const std::string epoch = text(*block, "epoch"); !epoch.empty()) {
        info.epoch = parse_epoch(epoch);
    }
    if (const auto bodies = block->find("bodies");
            bodies != block->end() && bodies->is_number_unsigned()) {
        info.bodies = bodies->get<uint64_t>();
    }
    if (const auto massive = block->find("massive_bodies");
            massive != block->end() && massive->is_number_unsigned()) {
        info.massive_bodies = massive->get<uint64_t>();
    }
    read_realism(*block, info);
    return info;
}

// What the hub shows of the entry's config, in `folder`, and whether it is ready or broken
void read_config(Entry& entry, const fs::path& folder) {
    try {
        const json config = read_json(entry.config);
        entry.info = scenario_info(config);
        // Relative to the config's folder, as Config resolves it
        entry.csv = folder / config.at("IO").at("universe_infile").get<std::string>();
        if (const auto sim = config.find("Simulation"); sim != config.end() && sim->is_object()) {
            entry.algorithm = text(*sim, "algorithm");
            entry.theta = number(*sim, "theta");
            entry.timestep_s = number(*sim, "timestep");
            entry.softening_length_m = number(*sim, "softening_length_m");
            entry.softening_factor = number(*sim, "softening_factor");
            entry.realism = config_realism(*sim);
        }
    }
    catch (const std::exception& e) {
        entry.status = Entry::Status::BROKEN;
        entry.error = fmt::format("Not a config that can be read: {}", message(e));
        return;
    }
    std::error_code ec;
    entry.csv_bytes = fs::file_size(entry.csv, ec);
    entry.status = ec ? Entry::Status::BROKEN : Entry::Status::READY;
    if (ec) {
        entry.error = fmt::format("Its bodies, {}, are missing", entry.csv.filename());
    }
}
}  // namespace


std::optional<ScenarioInfo> read_scenario_info(const fs::path& config_path) {
    try {
        return scenario_info(read_json(config_path));
    }
    catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<std::chrono::sys_seconds> parse_epoch(std::string_view text) {
    using namespace std::chrono;
    if (text.size() != 19 || text[4] != '-' || text[7] != '-' || text[10] != 'T'
            || text[13] != ':' || text[16] != ':') {
        return std::nullopt;
    }
    const int y = digits_at(text, 0, 4), mo = digits_at(text, 5, 2), d = digits_at(text, 8, 2);
    const int h = digits_at(text, 11, 2), mi = digits_at(text, 14, 2), s = digits_at(text, 17, 2);
    if (y < 1 || mo < 1 || d < 1 || h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 59) {
        return std::nullopt;
    }
    const year_month_day date{year(y), month(static_cast<unsigned>(mo)),
            day(static_cast<unsigned>(d))};
    if (!date.ok()) {
        return std::nullopt;
    }
    return sys_days(date) + hours(h) + minutes(mi) + seconds(s);
}

double realism_speed(std::span<const RealismOffer> offers,
        const Config::Simulation::Realism& realism) {
    // A step's time and the extra forces' time a step, in plain steps
    double steps = 1.0, extra = 0.0;
    for (const RealismOffer& offer : offers) {
        const Config::Simulation::Realism::Option* option =
                Config::Simulation::Realism::option(offer.option);
        if (!option || !realism.acts(*option)) {
            continue;
        }
        if (option->extra_force) {
            extra += 1.0 / (realism.extra_force_interval == 1 ? offer.speed : offer.interval_speed)
                     - 1.0;
        }
        else {
            steps /= offer.speed;
        }
    }
    // Every step, the extra forces kick with every Newtonian kick, the integrator's sub-steps'
    // too; every few steps, once a block
    const uint32_t interval = realism.extra_force_interval;
    return 1.0 / (steps + extra * (interval == 1 ? steps : 1.0 / interval));
}

std::vector<GeneratorEntry> parse_generator_list(std::string_view list_json) {
    std::vector<GeneratorEntry> entries;
    try {
        const json list = json::parse(list_json);
        if (!list.is_array()) {
            throw std::runtime_error("not a list");
        }
        for (const json& item : list) {
            entries.push_back({.name = item.at("name").get<std::string>(),
                    .group = item.at("group").get<std::string>(),
                    .summary = item.at("summary").get<std::string>()});
            // Configs are found and written by name
            const std::string& name = entries.back().name;
            if (name.empty() || name.front() == '.' || name.find('/') != std::string::npos) {
                throw std::runtime_error(fmt::format("`{}` isn't a file name", name));
            }
        }
    }
    catch (const std::exception& e) {
        throw std::runtime_error(
                fmt::format("The generator's list can't be read: {}", message(e)));
    }
    return entries;
}

bool is_algorithm(std::string_view algorithm, Config::Simulation::SimType simtype) {
    return std::ranges::equal(algorithm, Config::Simulation::simtype_to_string(simtype),
            [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
}

std::string algorithm_text(const Entry& entry) {
    using SimType = Config::Simulation::SimType;
    if (is_algorithm(entry.algorithm, SimType::BARNES_HUT_GPU) && entry.info
            && entry.info->massive_bodies
            && *entry.info->massive_bodies <= Constants::Simulation::GPU_DIRECT_MASSIVE_MAX) {
        return fmt::format("{} (direct)", entry.algorithm);
    }
    if (is_algorithm(entry.algorithm, SimType::ALL_PAIRS) || !entry.theta) {
        return entry.algorithm;
    }
    return fmt::format("{}, theta {:g}", entry.algorithm, *entry.theta);
}

std::vector<Entry> build_catalogue(const fs::path& folder,
        std::span<const GeneratorEntry> generator) {
    std::vector<Entry> entries;
    std::set<std::string> listed;
    std::error_code ec;
    for (const GeneratorEntry& scenario : generator) {
        Entry entry{.name = scenario.name, .group = scenario.group, .summary = scenario.summary,
                .config = folder / (scenario.name + ".json")};
        if (fs::exists(entry.config, ec)) {
            read_config(entry, folder);
        }
        entries.push_back(std::move(entry));
        listed.insert(scenario.name);
    }
    std::vector<Entry> others;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path& path = it->path();
        if (path.stem().extension() == ".bodies") {
            continue;  // output.bodies.json: a run's bodies' data, next to its output.csv
        }
        if (path.extension() == ".json" && it->is_regular_file(ec)
                && !listed.contains(path.stem().string())) {
            Entry entry{.name = path.stem().string(), .config = path};
            read_config(entry, folder);
            others.push_back(std::move(entry));
        }
    }
    std::ranges::sort(others, {}, &Entry::name);
    entries.insert(entries.end(), std::make_move_iterator(others.begin()),
            std::make_move_iterator(others.end()));
    return entries;
}
}  // namespace Hub
