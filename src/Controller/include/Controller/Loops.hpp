#pragma once

#include <atomic>
#include <filesystem>
#include <optional>

#include "Hub/ScenarioHub.hpp"
#include "SFML/Graphics/RenderWindow.hpp"
#include "Session/Session.hpp"
#include "Simulation/Simulation.hpp"
#include "Ui/Ui.hpp"


// The app's loops. They alone deal with the window, the mouse, the keyboard and the clock: they give
// the Controller each frame's time and cursor and the window's events, show what it draws, and set
// the window's cursor and frame rate. So everything else also runs without a window.
namespace Loops {
extern std::atomic<bool> sigint_flag;  // set by the SIGINT handler: ends any of them

// Runs the session's simulation in the window, which its graphics draw on, at the config's frame
// rate, until it finishes, the window closes, Ctrl+C or another scenario is picked in the hub
// (Esc), and returns the config to run next, if any
std::optional<std::filesystem::path> run(sf::RenderWindow& window, Session& session,
        Ui::Context& ui, Hub::ScenarioHub& hub);
// Runs the simulation without a window until it finishes or Ctrl+C
void run_headless(Simulation& sim);
// Runs the open hub alone in the window until a scenario is picked, whose config it returns, or
// the window closes or Ctrl+C
std::optional<std::filesystem::path> run_hub(sf::RenderWindow& window, Ui::Context& ui,
        Hub::ScenarioHub& hub);
// One frame that says that the scenario of `config_path` is loading
void show_loading(sf::RenderWindow& window, Ui::Context& ui,
        const std::filesystem::path& config_path);
}  // namespace Loops
