#include <cassert>
#include <filesystem>
#include <optional>
#include <signal.h>
#include <string_view>
#include <tuple>
#include <unistd.h>

#include "CLArgs/CLArgs.hpp"
#include "Constants/Constants.hpp"
#include "Controller/Controller.hpp"
#include "Hub/ScenarioHub.hpp"
#include "Logger/Logger.hpp"
#include "Session/Session.hpp"
#include "Text/Text.hpp"
#include "Ui/Ui.hpp"

// Signal handler can only use signal-safe code
void sigint_handler([[maybe_unused]] int signum) {
    assert(signum == SIGINT);
    constexpr std::string_view txt1 = "\nInterrupted (SIGINT)\n";
    std::ignore = write(STDERR_FILENO, txt1.data(), txt1.size());
    Controller::sigint_flag = true;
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
                    session->create_graphics(*window);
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

            session->write_output();  // also after an error of the simulation
            session->sim->rethrow_error();
        }
    }
    catch (const std::exception& e) {
        Log::error("{}", e.what());
        return 1;
    }
    return 0;
}
