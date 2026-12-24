#include "BodyData.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>

#include "Body/Body.hpp"
#include "Constants/Constants.hpp"
#include "Logger/Logger.hpp"

using json = nlohmann::json;


std::map<std::string, Config::BodyData> parse_body_data(const json& j_bodies) {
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

std::string body_data_to_string(const std::map<std::string, Config::BodyData>& body_data) {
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
