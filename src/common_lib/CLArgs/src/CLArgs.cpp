#include "CLArgs/CLArgs.hpp"

#include <filesystem>

#include "argparse/argparse.hpp"
#include "Logger/Logger.hpp"
#include "StopWatch/StopWatch.hpp"


using namespace argparse;
namespace fs = std::filesystem;

static Log::Verbosity parse_verbosity(const ArgumentParser& argparser) {
    const std::string verbosity_in = argparser.get("--verbosity");
    if (verbosity_in == "DEBUG") {
        return Log::Verbosity::DEBUG;
    }
    else if (verbosity_in == "INFO") {
        return Log::Verbosity::INFO;
    }
    else if (verbosity_in == "WARNING") {
        return Log::Verbosity::WARNING;
    }
    else if (verbosity_in == "ERROR") {
        return Log::Verbosity::ERROR;
    }
    else {
        Log::error("`{}` is not a valid verbosity level", verbosity_in);
        throw std::runtime_error("Failed to parse verbosity");
    }
}

static std::optional<fs::path> parse_config_path(const ArgumentParser& argparser) {
    const auto config = argparser.present("config");
    return config ? std::optional(fs::canonical(fs::path(*config))) : std::nullopt;
}

static std::optional<fs::path> parse_scenarios_path(const ArgumentParser& argparser) {
    const auto scenarios = argparser.present("--scenarios");
    if (!scenarios) {
        return std::nullopt;
    }
    fs::path folder = fs::canonical(fs::path(*scenarios));
    if (!fs::is_directory(folder)) {
        throw std::runtime_error(fmt::format("`{}` is not a folder", *scenarios));
    }
    return folder;
}

// The realism options that replace the config's, which they need
static Config::RealismOverrides parse_realism(const ArgumentParser& argparser, bool config) {
    Config::RealismOverrides realism;
    if (const auto list = argparser.present("--realism")) {
        realism.options = Config::RealismOverrides::options_from_list(*list);
    }
    realism.extra_force_interval = argparser.present<uint32_t>("--extra-force-interval");
    if (!realism.empty() && !config) {
        throw std::runtime_error("--realism and --extra-force-interval go with a config");
    }
    return realism;
}

CLArgs::CLArgs(int argc, const char* argv[]) {
    const StopWatch sw;
    ArgumentParser argparser("n-body");
    argparser.add_argument("--verbosity").default_value(std::string{"DEBUG"})
            .help("Specify verbosity: DEBUG/INFO/WARNING/ERROR").metavar("LEVEL").nargs(1);
    argparser.add_argument("--scenarios")
            .help("Folder of the scenario hub (default: the config's, else the repository's "
                  "scenarios/)")
            .metavar("DIR").nargs(1);
    std::string options;
    for (const Config::Simulation::Realism::Option& option : Config::Simulation::Realism::OPTIONS) {
        options += fmt::format("{}, ", option.name);
    }
    argparser.add_argument("--realism")
            .help(fmt::format("Realism options to run the config with instead of its own, "
                              "comma-separated: {}or none", options))
            .metavar("OPTIONS").nargs(1);
    argparser.add_argument("--extra-force-interval")
            .help("Steps between the extra forces' evaluations, instead of the config's")
            .metavar("STEPS").nargs(1).scan<'u', uint32_t>();
    argparser.add_argument("config")
            .help("Path to the JSON configuration file (none: open the scenario hub)")
            .metavar("CONFIG").nargs(argparse::nargs_pattern::optional);
    try {
        argparser.parse_args(argc, argv);
        Log::verbosity = parse_verbosity(argparser);
        config = parse_config_path(argparser);
        scenarios = parse_scenarios_path(argparser);
        realism = parse_realism(argparser, config.has_value());
    }
    catch (const std::exception& e) {
        Log::error("{}", e.what());
        std::cout << argparser << std::endl;
        throw std::runtime_error("Command line argument parsing failed");
    }
    Log::debug("Parsed command line: [{}]", sw);
}
