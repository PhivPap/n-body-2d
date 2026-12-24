#pragma once

#include <map>
#include <string>

#include "Config/Config.hpp"
#include "ConfigKeys.hpp"


// The Bodies section, for Config.cpp: what the rest of the program does with it is in Config.hpp

// Reads the section from the whole config's JSON
std::map<std::string, Config::BodyData> read_bodies(const ConfigKeys::json& config,
        ConfigKeys::Unread& unread);

// Checks the entries, and makes their directions unit vectors
bool check_bodies(std::map<std::string, Config::BodyData>& body_data,
        const ConfigKeys::Unread& unread);

// The entries by what they hold
std::string bodies_to_string(const std::map<std::string, Config::BodyData>& body_data);
