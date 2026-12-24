#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <unistd.h>

#include "Drive/App.hpp"
#include "Drive/Script.hpp"
#include "Logger/Logger.hpp"
#include "argparse/argparse.hpp"
#include "fmt/format.h"


namespace {
// "1600x900"
sf::Vector2u parse_size(const std::string& text) {
    sf::Vector2u size;
    char rest;
    if (std::sscanf(text.c_str(), "%ux%u%c", &size.x, &size.y, &rest) != 2) {
        throw std::runtime_error(fmt::format("`{}` isn't a size such as 1600x900", text));
    }
    return size;
}

Config::RealismOverrides parse_realism(const argparse::ArgumentParser& argparser) {
    Config::RealismOverrides realism;
    if (const auto list = argparser.present("--realism")) {
        realism.options = Config::RealismOverrides::options_from_list(*list);
    }
    realism.extra_force_interval = argparser.present<uint32_t>("--extra-force-interval");
    return realism;
}
}  // namespace


// Runs a config's scenario offscreen as a script says (Drive/App.hpp, Drive/Script.hpp): for
// pictures and videos of the app, its speed, and what it does with an input. Only what the script
// reports goes to stdout, a JSON object a line: the app's messages go to stderr.
int main(int argc, const char* argv[]) {
    argparse::ArgumentParser argparser("n-body-drive");
    argparser.add_description("Runs a scenario without a window, as a script says.");
    argparser.add_epilog(Drive::script_help());
    argparser.add_argument("config").help("the scenario's JSON configuration file");
    argparser.add_argument("script").help("the script's file, or - for the standard input");
    argparser.add_argument("--size").metavar("WxH").nargs(1)
            .help("the window's (default: the config's)");
    argparser.add_argument("--fps").metavar("FPS").default_value(60.0).nargs(1)
            .scan<'g', double>().help("frames a second of the frames' time");
    argparser.add_argument("--out").metavar("DIR").default_value(std::string(".")).nargs(1)
            .help("folder of the pictures");
    argparser.add_argument("--realism").metavar("OPTIONS").nargs(1)
            .help("realism options instead of the config's, as n-body takes them");
    argparser.add_argument("--extra-force-interval").metavar("STEPS").nargs(1)
            .scan<'u', uint32_t>()
            .help("steps between the extra forces' evaluations, instead of the config's");
    argparser.add_argument("--verbose").flag().help("the app's messages, not only its warnings");
    std::FILE* reports = fdopen(dup(STDOUT_FILENO), "w");
    try {
        argparser.parse_args(argc, argv);
        dup2(STDERR_FILENO, STDOUT_FILENO);
        Log::verbosity = argparser.get<bool>("--verbose") ? Log::Verbosity::DEBUG
                                                          : Log::Verbosity::WARNING;
        const double fps = argparser.get<double>("--fps");
        if (!(fps > 0.0)) {
            throw std::runtime_error("--fps must be above 0");
        }
        const auto size = argparser.present("--size");
        const std::string script = argparser.get("script");
        std::ifstream file;
        if (script != "-") {
            file.open(script);
            if (!file) {
                throw std::runtime_error(fmt::format("Failed to open `{}`", script));
            }
        }
        const std::filesystem::path out_dir = argparser.get("--out");
        std::filesystem::create_directories(out_dir);
        Drive::App app(argparser.get("config"), parse_realism(argparser),
                size ? std::optional(parse_size(*size)) : std::nullopt, fps);
        Drive::run_script(app, script == "-" ? std::cin : file, script, out_dir,
                [reports](const nlohmann::ordered_json& report) {
                    fmt::println(reports, "{}", report.dump());
                    std::fflush(reports);  // for a program that reads them as it writes the script
                });
    }
    catch (const std::exception& e) {
        fmt::println(stderr, "n-body-drive: {}", e.what());
        return 1;
    }
    return 0;
}
