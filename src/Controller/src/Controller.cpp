#include "Controller/Controller.hpp"

#include <chrono>
#include <utility>

#include "Controller/Timestep.hpp"
#include "Logger/Logger.hpp"


Controller::Controller(Session& session, Ui::Context& ui, Hub::ScenarioHub& hub)
        : session(session), sim(*session.sim), graphics(*session.graphics), ui(ui), hub(hub),
          timestep_max_s(session.scenario ? session.scenario->timestep_max_s : std::nullopt),
          intro_card(session.scenario),
          stats_update_rate_limiter(
                  std::chrono::duration<float>(1 / session.cfg.graphics.panel_update_hz)) {}

void Controller::set_input(const FrameInput& input) {
    this->input = input;
    graphics.set_input(input);
}

// Dear ImGui gets every event first. The view ignores presses and scrolls over the hub (as of the
// last frame), and the app's keys while it is open, except Esc, which opens and closes it. Releases
// always reach the view, or a drag that ends over the hub would go on. A press of any key or
// button also dismisses the intro card. The left button turns the camera (pans it with Shift;
// looks around in flight), the middle button pans it, and the right button selects. The button
// that grabs the view drags it until it is released: the other one changes nothing meanwhile, and
// a right press cancels it. Flight keys are held from their press to their release (or until the
// window loses the focus), which reaches the view while the hub is open too: polling the keyboard
// would miss what the window doesn't see. They are flight's alone, in flight or not; the other
// keys do the same in both, and their variants take Ctrl (Keys.hpp).
void Controller::handle_event(const sf::Event& event, bool shift) {
    ui.process_event(event);
    const bool over_ui = ImGui::GetIO().WantCaptureMouse;
    if (event.is<sf::Event::KeyPressed>() || event.is<sf::Event::MouseButtonPressed>()) {
        intro_card.dismiss();
    }
    if (const auto* resized = event.getIf<sf::Event::Resized>()) {
        graphics.resize_view(sf::Vector2f(resized->size));
    }
    else if (const auto* scrolled = event.getIf<sf::Event::MouseWheelScrolled>()) {
        if (!over_ui) {
            graphics.zoom_view(scrolled->delta, scrolled->position);
        }
    }
    else if (event.is<sf::Event::MouseLeft>()) {
        graphics.set_cursor_in_window(false);
    }
    else if (event.is<sf::Event::MouseEntered>()) {
        graphics.set_cursor_in_window(true);
    }
    else if (event.is<sf::Event::FocusLost>()) {
        graphics.release_flight_keys();
        tab_held = false;
    }
    else if (const auto* mouse_clicked = event.getIf<sf::Event::MouseButtonPressed>()) {
        if (over_ui) {
            return;
        }
        graphics.close_finder();  // a press beside it
        if (mouse_clicked->button == sf::Mouse::Button::Left && !view_button) {
            graphics.grab_view(graphics.is_flying() ? CameraRig::ViewDrag::LOOK
                               : shift              ? CameraRig::ViewDrag::PAN
                                                    : CameraRig::ViewDrag::TURN);
            view_button = mouse_clicked->button;
        }
        else if (mouse_clicked->button == sf::Mouse::Button::Middle && !view_button) {
            graphics.grab_view(CameraRig::ViewDrag::PAN);
            view_button = mouse_clicked->button;
        }
        else if (mouse_clicked->button == sf::Mouse::Button::Right) {
            graphics.grab_select(mouse_clicked->position);
            view_button = std::nullopt;
        }
    }
    else if (const auto* mouse_released = event.getIf<sf::Event::MouseButtonReleased>()) {
        if (mouse_released->button == view_button) {
            graphics.release_view();
            view_button = std::nullopt;
        }
        else if (mouse_released->button == sf::Mouse::Button::Right) {
            graphics.release_select(mouse_released->position);
        }
    }
    else if (const auto* key_released = event.getIf<sf::Event::KeyReleased>()) {
        if (key_released->scancode == sf::Keyboard::Scan::Tab) {
            tab_held = false;
        }
        else if (const auto key = Keys::flight_key(key_released->scancode)) {
            graphics.set_flight_key(*key, false);
        }
    }
    else if (const auto* key_pressed = event.getIf<sf::Event::KeyPressed>()) {
        const Press press = Keys::press(key_pressed->scancode, key_pressed->control);
        if ((hub.is_open() || graphics.is_finding()) && press.action != Action::HUB) {
            return;  // typed into the hub or the finder
        }
        if (const auto key = Keys::flight_key(key_pressed->scancode)) {
            graphics.set_flight_key(*key, true);
        }
        else if (press.action != Action::FLIGHT || !std::exchange(tab_held, true)) {
            perform(press);
        }
    }
}

void Controller::perform(const Press& press) {
    switch (press.action) {
    case Action::HUB:
        if (graphics.is_finding()) {
            graphics.close_finder();
        }
        else {
            hub.is_open() ? hub.close() : hub.open(session.config_path);
        }
        break;
    case Action::PAUSE:
        if (sim.get_state() == Simulation::State::PAUSED) {
            sim.run();
            graphics.notify_resumed();
        }
        else {
            sim.pause();
            graphics.notify_paused();
        }
        break;
    case Action::TIMESTEP:
        step_timestep(press.value);
        break;
    default:
        graphics.perform(press);
    }
}

void Controller::update_panels() {
    const auto sim_stats = sim.get_stats();
    graphics.update_simulation_stats({.iteration = sim_stats.iteration, .ips = sim_stats.ips,
            .real_elapsed_s = sim_stats.real_elapsed_s,
            .simulated_elapsed_s = sim_stats.simulated_elapsed_s,
            .timestep_s = sim.get_timestep()});
}

// Up or down, by a press of its key, as far as it goes
void Controller::step_timestep(int step) {
    const double timestep = sim.get_timestep();
    const double new_timestep = step > 0 ? Timestep::longer(timestep, timestep_max_s)
                                         : Timestep::shorter(timestep);
    if (new_timestep == timestep) {  // the press that reached the limit still changed it
        Log::warning("Reached {} timestep, cannot {} further", step > 0 ? "maximum" : "minimum",
                step > 0 ? "accelerate" : "decelerate");
    }
    else {
        sim.set_timestep(new_timestep);
        graphics.notify_timestep_changed(timestep, new_timestep);
    }
}

// The intro card is drawn before the view, whose hover tooltip goes over it
std::optional<std::filesystem::path> Controller::draw_frame() {
    if (stats_update_rate_limiter.due(input.time_s)) {
        update_panels();
    }
    hub.poll();
    ui.new_frame(input.cursor, input.time_s);
    intro_card.draw(ui.size(), input.time_s);
    graphics.draw_frame();
    const std::optional<std::filesystem::path> picked = hub.draw(ui.size(), session.config_path);
    ui.render();
    return picked;
}
