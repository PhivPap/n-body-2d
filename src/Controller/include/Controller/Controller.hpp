#pragma once

#include <filesystem>
#include <optional>

#include "Controller/Keys.hpp"
#include "Graphics/FrameInput.hpp"
#include "Graphics/Graphics.hpp"
#include "Hub/IntroCard.hpp"
#include "Hub/ScenarioHub.hpp"
#include "RLCaller/RLCaller.hpp"
#include "Session/Session.hpp"
#include "Simulation/Simulation.hpp"
#include "Ui/Ui.hpp"


// What the app does with its input, and a frame of everything it shows: the session's view, the
// panels, the hub and the intro card. It has no window: whoever runs the frames gives it their
// input and events, and shows what it draws on the graphics' target (Loops.hpp, in the window).
class Controller {
public:
    // `session` has graphics. The hub shows its config as running, and its Scenario block gives
    // the intro card and the largest timestep that the keys go to.
    Controller(Session& session, Ui::Context& ui, Hub::ScenarioHub& hub);
    // The time and the cursor of the events that follow, and of the next frame
    void set_input(const FrameInput& input);
    // An event of the window, but its closing. `shift`: whether a Shift key is held, which a
    // press of the left button takes.
    void handle_event(const sf::Event& event, bool shift);
    // Does what a key does (Keys::press()): the view does its own part of the actions
    void perform(const Press& press);
    // Draws the frame, and returns the config to run next once one is picked in the hub
    std::optional<std::filesystem::path> draw_frame();

private:
    Session& session;
    Simulation& sim;
    Graphics& graphics;
    Ui::Context& ui;
    Hub::ScenarioHub& hub;
    FrameInput input;
    const std::optional<double> timestep_max_s;  // the scenario's, if it has one
    Hub::IntroCard intro_card;
    RateLimiter stats_update_rate_limiter;
    std::optional<sf::Mouse::Button> view_button;  // the button dragging the view, if any
    bool tab_held = false;  // so that its key repeats don't toggle flight again

    void update_panels();
    void step_timestep(int step);
};
