#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <signal.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

#include "Body/Body.hpp"
#include "CLArgs/CLArgs.hpp"
#include "Config/Config.hpp"
#include "Constants/Constants.hpp"
#include "Controller/Controller.hpp"
#include "Graphics/Graphics.hpp"
#include "Hub/ScenarioHub.hpp"
#include "InputOutput/InputOutput.hpp"
#include "Logger/Logger.hpp"
#include "Simulation/AllPairs.hpp"
#include "Simulation/BarnesHut.hpp"
#ifdef NBODY_CUDA
#include "Simulation/BarnesHutCuda.hpp"
#endif
#include "Simulation/Simulation.hpp"
#include "Text/Text.hpp"
#include "Ui/Ui.hpp"

// Signal handler can only use signal-safe code
void sigint_handler([[maybe_unused]] int signum) {
    assert(signum == SIGINT);
    constexpr std::string_view txt1 = "\nInterrupted (SIGINT)\n";
    std::ignore = write(STDERR_FILENO, txt1.data(), txt1.size());
    Controller::sigint_flag = true;
}

std::unique_ptr<Simulation> create_sim(const Config::Simulation& sim_cfg, Bodies& bodies,
        const std::vector<Config::IndexedBodyData>& body_data) {
    if (sim_cfg.simtype == Config::Simulation::SimType::ALL_PAIRS) {
        return std::make_unique<AllPairsSim>(sim_cfg, bodies, body_data);
    }
    else if (sim_cfg.simtype == Config::Simulation::SimType::BARNES_HUT) {
        return std::make_unique<BarnesHut>(sim_cfg, bodies, body_data);
    }
#ifdef NBODY_CUDA
    else if (sim_cfg.simtype == Config::Simulation::SimType::BARNES_HUT_GPU) {
        return std::make_unique<BarnesHutCuda>(sim_cfg, bodies, body_data);
    }
#endif
    assert(false);
    return nullptr;
}

// A scenario's run: its config, with the run's realism options, and its Scenario block, its bodies
// with their entries of the Bodies section, their simulation and, with a window, their graphics.
// Destroyed in reverse: the simulation and the graphics keep references to the config and bodies.
struct Session {
    const Config cfg;
    const std::optional<Hub::ScenarioInfo> scenario;
    Bodies bodies;
    const std::vector<Config::IndexedBodyData> body_data;
    std::unique_ptr<Simulation> sim;
    std::optional<Graphics> graphics;

    Session(const fs::path& config_path, const Config::RealismOverrides& realism)
            : cfg(config_path, realism),
              scenario(Hub::read_scenario_info(config_path)),
              bodies(IO::parse_csv(cfg.io.universe_infile.string(), cfg.io.echo_bodies)),
              body_data(Config::index_body_data(cfg.body_data, bodies)),
              sim(create_sim(cfg.sim, bodies, body_data)) {}
};

// The universe's output's path with the extension .bodies.json (output.csv: output.bodies.json)
fs::path body_data_outfile(const fs::path& universe_outfile) {
    return fs::path(universe_outfile).replace_extension(".bodies.json");
}

// Writes the session's Bodies section as it is now next to the universe's output, if any entry
// changed: the frames that turn with their bodies, the poles that precessed and the spin rates that
// tides changed. A run from both continues where this one ended. Otherwise one that an earlier run
// wrote there, which the output no longer goes with, is removed.
void write_body_data_now(const Session& session) {
    const std::vector<Config::IndexedBodyData> now = session.sim->body_data_now(session.body_data);
    std::map<std::string, Config::BodyData> body_data = session.cfg.body_data;
    bool changed = false;
    for (size_t k = 0; k < now.size(); k++) {
        const Config::BodyData& start = session.body_data[k].data;
        const Config::BodyData& end = now[k].data;
        changed |= end.pole != start.pole || end.prime_meridian != start.prime_meridian
                   || end.spin_rate_rad_s != start.spin_rate_rad_s;
        body_data[session.bodies.id(now[k].index)] = end;
    }
    const fs::path path = body_data_outfile(session.cfg.io.universe_outfile);
    if (changed) {
        Config::write_body_data(path, body_data);
        Log::info("Wrote the bodies' turned frames and precessed poles to `{}`", path.string());
    }
    else if (std::error_code error; fs::remove(path, error)) {
        Log::info("Removed `{}`, an earlier run's: this one changed no entry", path.string());
    }
}

// "N-Body Sim - solar-system": the separator is ASCII, since X11's WM_NAME is Latin-1
sf::String window_title(const fs::path& config_path) {
    return sf::String("N-Body Sim - ") + Text::from_utf8(config_path.stem().string());
}

int main(int argc, const char* argv[]) {
    try {
        const CLArgs clargs(argc, argv);
        // The hub's folder: --scenarios, else the config's, else the repository's scenarios/
        Hub::ScenarioHub hub(clargs.scenarios ? *clargs.scenarios
                             : clargs.config  ? clargs.config->parent_path()
                                              : Hub::repository_scenarios());
        // The window, created for the first session that has one, at its resolution, or for the
        // hub, and Dear ImGui, which closes it, outlive the sessions drawn on them
        std::optional<sf::RenderWindow> window;
        std::optional<Ui::Context> ui;
        std::optional<fs::path> config_path = clargs.config;
        // The command line's realism options for its config, which the hub then shows and keeps
        if (config_path && !clargs.realism.empty()) {
            hub.choose_realism(*config_path, clargs.realism);
        }
        if (!config_path) {
            signal(SIGINT, sigint_handler);  // which ends the hub too
            window.emplace(sf::VideoMode(Constants::Ui::HUB_RESOLUTION), "N-Body Sim");
            ui.emplace(*window);
            hub.open(std::nullopt);
            config_path = Controller::run_hub(*window, *ui, hub);
        }
        // An error in the command line's config ends the program, before any window opens. A
        // config picked in the hub runs in the window, and if it fails to load, the hub says why.
        bool from_command_line = clargs.config.has_value();
        while (config_path) {
            std::optional<Session> session;
            try {
                session.emplace(*config_path, hub.realism(*config_path));
                if (window || session->cfg.graphics.enabled) {
                    if (!window) {
                        window.emplace(
                                sf::VideoMode(sf::Vector2u(session->cfg.graphics.resolution)),
                                window_title(*config_path));
                        ui.emplace(*window);
                    }
                    else {
                        window->setTitle(window_title(*config_path));
                    }
                    session->graphics.emplace(session->cfg, session->bodies, session->body_data,
                            session->scenario ? session->scenario->epoch : std::nullopt,
                            session->scenario ? session->scenario->timestep_max_s : std::nullopt,
                            session->sim->uses_tree(), *window);
                }
            }
            catch (const std::exception& e) {
                if (from_command_line || !window) {
                    throw;
                }
                Log::error("{}", e.what());
                hub.set_load_error(*config_path, e.what());
                session.reset();  // what loaded of it (bodies, a simulation's GPU memory)
                window->setTitle("N-Body Sim");
                hub.open(*config_path);
                config_path = Controller::run_hub(*window, *ui, hub);
                continue;
            }
            hub.set_load_error(*config_path, std::nullopt);
            from_command_line = false;

            signal(SIGINT, sigint_handler);

            const fs::path running = *config_path;
            config_path = std::nullopt;
            if (session->graphics) {
                config_path = Controller(session->cfg, *session->sim, *session->graphics, *ui,
                        hub, running, session->scenario).run();
                if (config_path) {
                    Controller::show_loading(*window, *ui, *config_path);
                }
            }
            else {
                Controller::run_headless(*session->sim);
            }

            // Also after a simulation error: `bodies` holds the last state it reached (whose
            // velocities may then lag its positions by half a step)
            IO::write_csv(session->cfg.io.universe_outfile.string(), session->bodies);
            write_body_data_now(*session);
            session->sim->rethrow_error();
        }
    }
    catch (const std::exception& e) {
        Log::error("{}", e.what());
        return 1;
    }
    return 0;
}
