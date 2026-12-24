#pragma once

#include <map>
#include <string>

#include "Config/Config.hpp"
#include "nlohmann/json.hpp"


// The Bodies section: an object (it throws otherwise) of objects with any of "radius_m",
// "spin_rate_rad_s", "moment_of_inertia", "love_number", "time_lag_s" and "albedo" (numbers),
// "relativistic" (a boolean), "zonal" (an array of numbers), "tesseral" (an array of arrays of
// [C, S] pairs), "pole" and "prime_meridian" (arrays of 3 numbers)
std::map<std::string, Config::BodyData> parse_body_data(const nlohmann::json& j_bodies);

// The Bodies section's entries, by what they hold
std::string body_data_to_string(const std::map<std::string, Config::BodyData>& body_data);
