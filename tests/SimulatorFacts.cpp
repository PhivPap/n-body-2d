#include <iostream>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "Body/Body.hpp"
#include "Config/Config.hpp"
#include "Constants/Constants.hpp"
#include "Hub/Catalogue.hpp"
#include "Logger/Logger.hpp"
#include "NamedBodies/NamedBodies.hpp"
#include "Render/RenderGroups.hpp"
#include "nlohmann/json.hpp"

using json = nlohmann::json;


// simulator-facts: what the scenario generator repeats of this code, as JSON on the standard
// output, for generator_mirrors_test.py to compare with the generator's: names and limits, and what
// the code makes of the ids and realism options that the test gives it on the standard input, as
// {"ids": [id, ...], "universes": [[id, ...], ...],
//  "offers": [{"option", "speed", "interval_speed"}, ...],
//  "runs": [{"on": [option, ...], "interval": steps}, ...]}
namespace {
json constants() {
    using namespace Constants;
    return {{"G", Simulation::G}, {"SPEED_OF_LIGHT", Simulation::SPEED_OF_LIGHT},
            {"TIMESTEP_RANGE", Simulation::TIMESTEP_RANGE},
            {"THREADS_RANGE", Simulation::THREADS_RANGE},
            {"GPU_DIRECT_MASSIVE_MAX", Simulation::GPU_DIRECT_MASSIVE_MAX},
            {"ALBEDO_MAX", Simulation::ALBEDO_MAX},
            {"CAMERA_DISTANCE_RANGE", Graphics::CAMERA_DISTANCE_RANGE},
            {"GROUP_BRIGHTNESS_RANGE", Graphics::GROUP_BRIGHTNESS_RANGE},
            {"NAMED_GROUP_MAX_SIZE", Graphics::NAMED_GROUP_MAX_SIZE},
            {"NAMED_SEQUENCE_MAX_SIZE", Graphics::NAMED_SEQUENCE_MAX_SIZE},
            {"LEGEND_GROUPS_MAX", Graphics::LEGEND_GROUPS_MAX}};
}

json algorithms() {
    using enum Config::Simulation::SimType;
    json names;
    for (const auto simtype : {ALL_PAIRS, BARNES_HUT, BARNES_HUT_GPU}) {
        names.push_back(Config::Simulation::simtype_to_string(simtype));
    }
    return names;
}

json color_modes() {
    using enum Config::Graphics::ColorMode;
    json names;
    for (const auto mode : {WHITE, GROUPS, SPEED, DOPPLER, DENSITY}) {
        names.push_back(Config::Graphics::color_mode_to_string(mode));
    }
    return names;
}

json realism_options() {
    json options;
    for (const auto& option : Config::Simulation::Realism::OPTIONS) {
        options.push_back({{"name", option.name}, {"needs", option.needs},
                {"extra_force", option.extra_force}});
    }
    return options;
}

// The names of the legend's rows for bodies with these ids
json legend(std::vector<std::string> ids) {
    using namespace Constants::Graphics;
    using Vectors = std::vector<sf::Vector3<double>>;
    const size_t n = ids.size();
    const Bodies bodies(std::move(ids), std::vector<double>(n), Vectors(n), Vectors(n));
    const RenderGroups groups(bodies,
            group_ids(bodies, NAMED_GROUP_MAX_SIZE, NAMED_SEQUENCE_MAX_SIZE), {});
    json names = json::array();
    for (const uint32_t row : groups.legend()) {
        names.push_back(groups.groups()[row].name);
    }
    return names;
}

double realism_speed(std::span<const Hub::RealismOffer> offers, const json& run) {
    using Realism = Config::Simulation::Realism;
    Realism realism{};
    for (const std::string option : run.at("on")) {
        realism.*Realism::option(option)->on = true;
    }
    realism.extra_force_interval = run.at("interval");
    return Hub::realism_speed(offers, realism);
}
}  // namespace


int main() {
    Log::verbosity = Log::Verbosity::ERROR;  // the output is JSON alone
    const json asked = json::parse(std::cin);
    json facts = {{"constants", constants()}, {"algorithms", algorithms()},
            {"color_modes", color_modes()}, {"realism_options", realism_options()}};
    for (const std::string id : asked.at("ids")) {
        facts["id_groups"].push_back(id_group(id));
    }
    for (const auto& ids : asked.at("universes")) {
        facts["legends"].push_back(legend(ids));
    }
    std::vector<Hub::RealismOffer> offers;
    for (const auto& offer : asked.at("offers")) {
        offers.push_back({.option = offer.at("option"), .speed = offer.at("speed"),
                .interval_speed = offer.at("interval_speed")});
    }
    for (const auto& run : asked.at("runs")) {
        facts["realism_speeds"].push_back(realism_speed(offers, run));
    }
    std::cout << facts << '\n';
}
