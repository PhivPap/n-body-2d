#include "Config/Config.hpp"

#include <algorithm>
#include <ranges>

#include "Logger/Logger.hpp"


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
