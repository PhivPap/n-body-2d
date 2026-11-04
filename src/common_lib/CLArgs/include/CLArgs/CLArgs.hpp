#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "Config/Config.hpp"

namespace fs = std::filesystem;

struct CLArgs {
    std::optional<fs::path> config;     // none: the scenario hub opens
    std::optional<fs::path> scenarios;  // the hub's folder
    Config::RealismOverrides realism;   // the config's realism options, replaced
    CLArgs() = delete;
    CLArgs(int argc, const char* argv[]);
};
