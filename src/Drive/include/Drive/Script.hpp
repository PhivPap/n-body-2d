#pragma once

#include <filesystem>
#include <functional>
#include <istream>
#include <string>

#include "Drive/App.hpp"
#include "nlohmann/json.hpp"


namespace Drive {
// The commands of a script, one a line, with what they do: --help's
std::string script_help();

// Runs a script on the app: its pictures go to the folder `out_dir`, and what it reports to
// `report`, an object at a time. Throws std::runtime_error if a command fails, or isn't one, with
// `name`, the script's, and the command's line.
void run_script(App& app, std::istream& script, const std::string& name,
        const std::filesystem::path& out_dir,
        const std::function<void(const nlohmann::ordered_json&)>& report);
}  // namespace Drive
