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
        using Action = Keys::Action;
        const Keys::Press press = Keys::press(key_pressed->scancode, key_pressed->control);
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

void Controller::perform(Keys::Press press) {
    using Action = Keys::Action;
    switch (press.action) {
    case Action::HUB:
        if (graphics.is_finding()) {
            graphics.close_finder();
        }
        else {
            hub.is_open() ? hub.close() : hub.open(session.config_path);
        }
        break;
    case Action::FLIGHT:
        graphics.toggle_flight();
        break;
    case Action::FIND:
        graphics.open_finder();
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
    case Action::GRID:
        graphics.toggle_grid();
        break;
    case Action::SELECTION_HIGHLIGHT:
        graphics.toggle_selection_show();
        break;
    case Action::SELECTION_CENTER_OF_MASS:
        graphics.toggle_selection_show_center_of_mass();
        break;
    case Action::FOLLOW:
        graphics.toggle_follow();
        break;
    case Action::TRACK:
        graphics.toggle_track();
        break;
    case Action::TRAILS_FRAME:
        graphics.toggle_trails_frame();
        break;
    case Action::CENTER:
        graphics.center_on_selection_center_of_mass();
        break;
    case Action::FRAME:
        graphics.frame_selection();
        break;
    case Action::PROJECTION:
        graphics.toggle_projection();
        break;
    case Action::TOP_VIEW:
        graphics.top_view();
        break;
    case Action::RESET_VIEW:
        graphics.reset_view();
        break;
    case Action::SELECTION_ORBIT:
        graphics.toggle_selection_orbit();
        break;
    case Action::NAMED_ORBITS:
        graphics.toggle_named_orbits();
        break;
    case Action::LABELS:
        graphics.toggle_labels();
        break;
    case Action::MASS_SIZES:
        graphics.toggle_mass_scaled_markers();
        break;
    case Action::COLOR_MODE:
        graphics.cycle_color_mode();
        break;
    case Action::EXPOSURE_LOCK:
        graphics.toggle_exposure_lock();
        break;
    case Action::EXPOSURE_DOWN:
        graphics.exposure_decrease();
        break;
    case Action::EXPOSURE_UP:
        graphics.exposure_increase();
        break;
    case Action::BLOOM:
        graphics.toggle_bloom();
        break;
    case Action::LIGHT:
        graphics.toggle_lighting();
        break;
    case Action::TOGGLE_GROUP:
        graphics.toggle_group(press.row);
        break;
    case Action::SOLO_GROUP:
        graphics.solo_group(press.row);
        break;
    case Action::ALL_GROUPS:
        graphics.show_all_groups();
        break;
    case Action::TIMESTEP_DOWN:
        timestep_decrease();
        break;
    case Action::TIMESTEP_UP:
        timestep_increase();
        break;
    case Action::TRAILS_SHORTER:
        graphics.trails_length_decrease();
        break;
    case Action::TRAILS_LONGER:
        graphics.trails_length_increase();
        break;
    case Action::BODY_SIZE_UP:
        graphics.body_size_increase();
        break;
    case Action::BODY_SIZE_DOWN:
        graphics.body_size_decrease();
        break;
    case Action::STRETCH_UP:
        graphics.stretch_increase();
        break;
    case Action::STRETCH_DOWN:
        graphics.stretch_decrease();
        break;
    case Action::COMMANDS_PANEL:
        graphics.toggle_commands_panel();
        break;
    case Action::CONFIG_PANEL:
        graphics.toggle_config_panel();
        break;
    case Action::STATS_PANEL:
        graphics.toggle_stats_panel();
        break;
    case Action::ACTION_LOG_PANEL:
        graphics.toggle_action_log_panel();
        break;
    case Action::INSPECTOR_PANEL:
        graphics.toggle_inspector_panel();
        break;
    case Action::LEGEND_PANEL:
        graphics.toggle_legend_panel();
        break;
    case Action::NONE:
    case Action::COUNT:
        break;
    }
}

void Controller::update_panels() {
    const auto sim_stats = sim.get_stats();
    graphics.update_simulation_stats({.iteration = sim_stats.iteration, .ips = sim_stats.ips,
            .real_elapsed_s = sim_stats.real_elapsed_s,
            .simulated_elapsed_s = sim_stats.simulated_elapsed_s,
            .timestep_s = sim.get_timestep()});
}

void Controller::timestep_increase() {
    const double timestep = sim.get_timestep();
    const double new_timestep = Timestep::longer(timestep, timestep_max_s);
    if (new_timestep == timestep) {  // the press that reached the limit still changed it
        Log::warning("Reached maximum timestep, cannot accelerate further");
    }
    else {
        sim.set_timestep(new_timestep);
        graphics.notify_timestep_changed(timestep, new_timestep);
    }
}

void Controller::timestep_decrease() {
    const double timestep = sim.get_timestep();
    const double new_timestep = Timestep::shorter(timestep);
    if (new_timestep == timestep) {
        Log::warning("Reached minimum timestep, cannot decelerate further");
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
