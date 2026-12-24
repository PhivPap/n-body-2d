#include "BodyData.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>
#include <stdexcept>

#include "Body/Body.hpp"
#include "Constants/Constants.hpp"
#include "Logger/Logger.hpp"

using namespace ConfigKeys;


// A body's keys, all optional
static void keys(Config::BodyData& data, auto&& key) {
    using namespace Constants::Simulation;
    key("radius_m", data.radius_m, above_0("{} must be > 0"));
    key("relativistic", data.relativistic, OPTIONAL);
    key("zonal", data.zonal, OPTIONAL);
    key("tesseral", data.tesseral, OPTIONAL);
    key("pole", data.pole);
    key("prime_meridian", data.prime_meridian);
    key("spin_rate_rad_s", data.spin_rate_rad_s, at_least_0("must be >= 0"));
    key("moment_of_inertia", data.moment_of_inertia, above_0_to(MOMENT_OF_INERTIA_MAX));
    key("love_number", data.love_number, from_0_to(LOVE_NUMBER_MAX));
    key("time_lag_s", data.time_lag_s, at_least_0("must be >= 0"));
    key("albedo", data.albedo, from_0_to(ALBEDO_MAX));
}

std::map<std::string, Config::BodyData> read_bodies(const json& config, Unread& unread) {
    std::map<std::string, Config::BodyData> body_data;
    Reader(config, "Config", unread)("Bodies", body_data);
    return body_data;
}

// The harmonics have as many coefficients as their degrees have, each below 1 in magnitude
static void check_harmonics(const Config::BodyData& data, Checker& key) {
    using namespace Constants::Simulation;
    const std::vector<double>& zonal = data.zonal;
    if (zonal.size() > ZONAL_DEGREE_MAX - 1) {
        key.error("zonal", "has {} coefficients, more than J2 to J{}", zonal.size(),
                ZONAL_DEGREE_MAX);
    }
    for (size_t k = 0; k < zonal.size(); k++) {
        if (!(std::abs(zonal[k]) < HARMONIC_COEFFICIENT_MAX)) {
            key.error("zonal", "J{} = {} must be below {} in magnitude", k + 2, zonal[k],
                    HARMONIC_COEFFICIENT_MAX);
        }
    }
    const Tesseral& tesseral = data.tesseral;
    if (tesseral.size() > TESSERAL_DEGREE_MAX - 1) {
        key.error("tesseral", "has {} degrees, more than 2 to {}", tesseral.size(),
                TESSERAL_DEGREE_MAX);
    }
    for (size_t k = 0; k < tesseral.size(); k++) {
        const size_t degree = k + 2;
        if (tesseral[k].size() != degree) {
            key.error("tesseral", "degree {} has {} orders, not {}", degree, tesseral[k].size(),
                    degree);
        }
        for (size_t order = 1; order <= tesseral[k].size(); order++) {
            const auto [c, s] = tesseral[k][order - 1];
            if (!(std::abs(c) < HARMONIC_COEFFICIENT_MAX
                        && std::abs(s) < HARMONIC_COEFFICIENT_MAX)) {
                key.error("tesseral", "C{}{} = {}, S{}{} = {} must be below {} in magnitude",
                        degree, order, c, degree, order, s, HARMONIC_COEFFICIENT_MAX);
            }
        }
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

// Makes the pole and the prime meridian unit vectors, normal to each other
static void check_directions(Config::BodyData& data, Checker& key) {
    if (data.pole && key.was_read("pole")) {
        if (const auto unit = unit_vector(*data.pole)) {
            *data.pole = *unit;
        }
        else {
            key.error("pole", "{} is not a direction", shown(*data.pole));
        }
    }
    if (data.prime_meridian && key.was_read("prime_meridian")) {
        // Made normal to the pole: what of it lies along the pole is a generated config's rounding
        const auto unit = unit_vector(*data.prime_meridian);
        const sf::Vector3<double> equatorial = unit && data.pole
                ? *unit - unit->dot(*data.pole) * *data.pole : sf::Vector3<double>();
        if (equatorial.length() > Constants::Simulation::PRIME_MERIDIAN_MIN_SINE) {
            *data.prime_meridian = equatorial / equatorial.length();
        }
        else {
            key.error("prime_meridian", "{} needs a pole, and a direction away from it",
                    shown(*data.prime_meridian));
        }
    }
}

// What a key needs of the others
static void check_needs(const Config::BodyData& data, Checker& key) {
    const auto needs = [&key](std::string_view path, bool met, std::string_view needed) {
        if (!met) {
            key.error(path, "needs {}", needed);
        }
    };
    needs("zonal", data.zonal.empty() || (data.radius_m && data.pole), "radius_m and pole");
    needs("tesseral",
            data.tesseral.empty()
                    || (data.radius_m && data.pole && data.prime_meridian && data.spin_rate_rad_s),
            "radius_m, pole, prime_meridian and spin_rate_rad_s");
    needs("spin_rate_rad_s", !data.spin_rate_rad_s || data.pole, "pole");
    // A rate that couldn't be read may be above 0
    const bool spins = data.spin_rate_rad_s > 0.0 || !key.was_read("spin_rate_rad_s");
    needs("moment_of_inertia", !data.moment_of_inertia || (data.radius_m && spins),
            "radius_m and a spin_rate_rad_s above 0");
    needs("love_number", !data.love_number || data.radius_m, "radius_m");
    needs("time_lag_s", !data.time_lag_s || data.love_number, "love_number");
}

static bool check(Config::BodyData& data, const std::string& id, const Unread& unread) {
    Checker key(entry_name("Config", "Bodies", id), unread);
    keys(data, key);
    check_harmonics(data, key);
    check_directions(data, key);
    check_needs(data, key);
    return key.ok;
}

bool check_bodies(std::map<std::string, Config::BodyData>& body_data, const Unread& unread) {
    bool ok = !unread.contains("Config::Bodies");
    for (auto& [id, data] : body_data) {
        ok &= check(data, id, unread);
    }
    return ok;
}

bool Config::BodyData::validate(const std::string& id) {
    return check(*this, id, {});
}

std::string bodies_to_string(const std::map<std::string, Config::BodyData>& body_data) {
    const auto count = [&body_data](const auto& has) {
        return std::count_if(body_data.begin(), body_data.end(),
                [&has](const auto& entry) { return has(entry.second); });
    };
    Printer line("Bodies");
    line("entries", body_data.size());
    line("with a radius",
            count([](const Config::BodyData& data) { return data.radius_m.has_value(); }));
    line("relativistic", count([](const Config::BodyData& data) { return data.relativistic; }));
    line("oblate", count([](const Config::BodyData& data) { return !data.zonal.empty(); }));
    line("with tesseral terms",
            count([](const Config::BodyData& data) { return !data.tesseral.empty(); }));
    line("with a spin",
            count([](const Config::BodyData& data) { return data.moment_of_inertia.has_value(); }));
    line("tidal", count([](const Config::BodyData& data) { return data.love_number.has_value(); }));
    line("with an albedo",
            count([](const Config::BodyData& data) { return data.albedo.has_value(); }));
    return line.text;
}

std::map<std::string, Config::BodyData> Config::read_body_data(const fs::path& path) {
    const std::string section = "the Bodies section of `" + path.string() + "`";
    std::map<std::string, BodyData> body_data;
    Unread unread;
    try {
        body_data = read_bodies(read_object(path), unread);
    }
    catch (const std::exception& e) {
        Log::error("{}", e.what());
        throw std::runtime_error("Failed to parse " + section);
    }
    const bool ok = check_bodies(body_data, unread);
    if (!unread.empty()) {
        throw std::runtime_error("Failed to parse " + section);
    }
    if (!ok) {
        throw std::runtime_error("Failed to validate " + section);
    }
    return body_data;
}

// Writes the keys that an entry has. Numbers are written in the shortest form that reads back
// exactly (nlohmann's).
class Writer {
public:
    json entry = json::object();

    void operator()(const char* key, bool on, const auto&...) {
        if (on) {
            entry[key] = true;
        }
    }
    template <typename T>
    void operator()(const char* key, const std::vector<T>& list, const auto&...) {
        if (!list.empty()) {
            entry[key] = list;
        }
    }
    void operator()(const char* key, const std::optional<double>& number, const auto&...) {
        if (number) {
            entry[key] = *number;
        }
    }
    void operator()(const char* key, const std::optional<sf::Vector3<double>>& v, const auto&...) {
        if (v) {
            entry[key] = json::array({v->x, v->y, v->z});
        }
    }
};

void Config::write_body_data(const fs::path& path,
        const std::map<std::string, BodyData>& body_data) {
    json j_bodies = json::object();
    for (auto [id, data] : body_data) {
        Writer key;
        keys(data, key);
        j_bodies[id] = std::move(key.entry);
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
