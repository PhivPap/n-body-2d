#include "Controller/Controller.hpp"

#include <cfloat>
#include <cmath>
#include <csignal>
#include <unistd.h>

#include "Constants/Constants.hpp"
#include "Controller/Keys.hpp"
#include "Controller/Timestep.hpp"
#include "Logger/Logger.hpp"
#include "Logger/Time.hpp"
#include "Ui/Widgets.hpp"


// A signal handler may only use lock-free atomics, and not volatile std::sig_atomic_t from another
// thread, which it may run on
static_assert(std::atomic<bool>::is_always_lock_free);
std::atomic<bool> Controller::sigint_flag = false;

Controller::Controller(const Config& cfg, Simulation& sim, Graphics& graphics, Ui::Context& ui,
        Hub::ScenarioHub& hub, const std::filesystem::path& config_path,
        std::optional<Hub::ScenarioInfo> scenario)
        : sim(sim), graphics(graphics), ui(ui), hub(hub), config_path(config_path),
          timestep_max_s(scenario ? scenario->timestep_max_s : std::nullopt),
          intro_card(std::move(scenario)),
          stats_update_rate_limiter(
                  std::chrono::duration<float>(1 / cfg.graphics.panel_update_hz)) {}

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
void Controller::handle_events(sf::RenderWindow& window) {
    while (const std::optional event = window.pollEvent()) {
        ui.process_event(*event);
        const bool over_ui = ImGui::GetIO().WantCaptureMouse;
        if (event->is<sf::Event::KeyPressed>() || event->is<sf::Event::MouseButtonPressed>()) {
            intro_card.dismiss();
        }
        if (event->is<sf::Event::Closed>()) {
            window.close();
            Log::info("Closed window");
        }
        else if (const auto* resized = event->getIf<sf::Event::Resized>()) {
            graphics.resize_view(sf::Vector2f(resized->size));
        }
        else if (const auto* scrolled = event->getIf<sf::Event::MouseWheelScrolled>()) {
            if (!over_ui) {
                graphics.zoom_view(scrolled->delta, scrolled->position);
            }
        }
        else if (event->is<sf::Event::MouseLeft>()) {
            graphics.set_cursor_in_window(false);
        }
        else if (event->is<sf::Event::MouseEntered>()) {
            graphics.set_cursor_in_window(true);
        }
        else if (event->is<sf::Event::FocusLost>()) {
            graphics.release_flight_keys();
            tab_held = false;
        }
        else if (const auto* mouse_clicked = event->getIf<sf::Event::MouseButtonPressed>()) {
            if (over_ui) {
                continue;
            }
            graphics.close_finder();  // a press beside it
            if (mouse_clicked->button == sf::Mouse::Button::Left && !view_button) {
                const bool shift = sf::Keyboard::isKeyPressed(sf::Keyboard::Key::LShift)
                                   || sf::Keyboard::isKeyPressed(sf::Keyboard::Key::RShift);
                graphics.grab_view(graphics.is_flying() ? Graphics::ViewDrag::LOOK
                                   : shift              ? Graphics::ViewDrag::PAN
                                                        : Graphics::ViewDrag::TURN);
                view_button = mouse_clicked->button;
            }
            else if (mouse_clicked->button == sf::Mouse::Button::Middle && !view_button) {
                graphics.grab_view(Graphics::ViewDrag::PAN);
                view_button = mouse_clicked->button;
            }
            else if (mouse_clicked->button == sf::Mouse::Button::Right) {
                graphics.grab_select(mouse_clicked->position);
                view_button = std::nullopt;
            }
        }
        else if (const auto* mouse_released = event->getIf<sf::Event::MouseButtonReleased>()) {
            if (mouse_released->button == view_button) {
                graphics.release_view();
                view_button = std::nullopt;
            }
            else if (mouse_released->button == sf::Mouse::Button::Right) {
                graphics.release_select(mouse_released->position);
            }
        }
        else if (const auto* key_released = event->getIf<sf::Event::KeyReleased>()) {
            if (key_released->scancode == sf::Keyboard::Scan::Tab) {
                tab_held = false;
            }
            else if (const auto key = Keys::flight_key(key_released->scancode)) {
                graphics.set_flight_key(*key, false);
            }
        }
        else if (const auto* key_pressed = event->getIf<sf::Event::KeyPressed>()) {
            using Action = Keys::Action;
            const Keys::Press press = Keys::press(key_pressed->scancode, key_pressed->control);
            if (press.action == Action::HUB) {
                if (graphics.is_finding()) {
                    graphics.close_finder();
                }
                else {
                    hub.is_open() ? hub.close() : hub.open(config_path);
                }
                continue;
            }
            if (hub.is_open() || graphics.is_finding()) {
                continue;  // typed into the hub or the finder
            }
            if (const auto key = Keys::flight_key(key_pressed->scancode)) {
                graphics.set_flight_key(*key, true);
                continue;
            }
            switch (press.action) {
            case Action::FLIGHT:
                if (!tab_held) {
                    graphics.toggle_flight();
                }
                tab_held = true;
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
            case Action::HUB:
            case Action::COUNT:
                break;
            }
        }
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
    if (new_timestep < timestep * Constants::Simulation::TIMESTEP_CHANGE_FACTOR) {
        Log::warning("Reached maximum timestep, cannot accelerate further");
    }
    if (new_timestep != timestep) {
        sim.set_timestep(new_timestep);
        graphics.notify_timestep_changed(timestep, new_timestep);
    }
}

void Controller::timestep_decrease() {
    const double timestep = sim.get_timestep();
    const double new_timestep = Timestep::shorter(timestep);
    if (new_timestep > timestep / Constants::Simulation::TIMESTEP_CHANGE_FACTOR) {
        Log::warning("Reached minimum timestep, cannot decelerate further");
    }
    if (new_timestep != timestep) {
        sim.set_timestep(new_timestep);
        graphics.notify_timestep_changed(timestep, new_timestep);
    }
}

std::optional<std::filesystem::path> Controller::run() {
    StopWatch sw;
    sim.run();
    sf::RenderWindow& window = graphics.get_window();
    std::optional<std::filesystem::path> next;
    while (!next && !sim.is_finished() && !sigint_flag && window.isOpen()) {
        handle_events(window);
        if (!window.isOpen()) {
            break;  // closed: nothing to draw on
        }
        stats_update_rate_limiter.try_call(std::bind(&Controller::update_panels, this));
        hub.poll();
        ui.new_frame();
        // Before the frame, whose hover tooltip goes over it
        intro_card.draw(window.getSize());
        graphics.draw_frame();
        next = hub.draw(window.getSize(), config_path);
        ui.render();
        window.display();
    }
    // Also joins the threads of a finished simulation
    if (sim.get_state() == Simulation::State::RUNNING) {
        sim.pause();
    }
    Log::debug("Sim done: [{}]", sw);
    return next;
}

std::optional<std::filesystem::path> Controller::run_hub(sf::RenderWindow& window,
        Ui::Context& ui, Hub::ScenarioHub& hub) {
    window.setFramerateLimit(Constants::Ui::HUB_FPS);  // until a scenario sets its own
    std::optional<std::filesystem::path> picked;
    while (!picked && !sigint_flag && window.isOpen()) {
        while (const std::optional event = window.pollEvent()) {
            ui.process_event(*event);
            if (event->is<sf::Event::Closed>()) {
                window.close();
                Log::info("Closed window");
            }
            else if (const auto* resized = event->getIf<sf::Event::Resized>()) {
                window.setView(sf::View(sf::FloatRect({0.f, 0.f}, sf::Vector2f(resized->size))));
            }
        }
        if (!window.isOpen()) {
            break;
        }
        hub.poll();
        ui.new_frame();
        window.clear(Constants::Graphics::BG_COLOR);
        picked = hub.draw(window.getSize(), std::nullopt);
        ui.render();
        window.display();
    }
    return picked;
}

void Controller::show_loading(sf::RenderWindow& window, Ui::Context& ui,
        const std::filesystem::path& config_path) {
    const std::string text = fmt::format("Loading {}…", config_path.stem().string());
    ImFont* font = Ui::fonts().heading;
    const ImVec2 size = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.f, text.c_str());
    const sf::Vector2f window_size(window.getSize());
    ui.new_frame();
    window.clear(Constants::Graphics::BG_COLOR);
    const ImVec2 pos(std::round((window_size.x - size.x) / 2.f),
            std::round((window_size.y - size.y) / 2.f));
    ImGui::GetForegroundDrawList()->AddText(font, font->FontSize, pos,
            Ui::u32(Constants::Ui::TEXT), text.c_str());
    ui.render();
    window.display();
}

void Controller::run_headless(Simulation& sim) {
    using namespace std::chrono_literals;
    StopWatch sw;
    StopWatch progress_sw;
    sim.run();
    while (!sim.is_finished() && !sigint_flag) {
        std::this_thread::sleep_for(10ms);
        if (progress_sw.duration<std::chrono::seconds>() >= 10s) {
            progress_sw.reset();
            const auto stats = sim.get_stats();
            Log::info("Iteration {} ({:.1f} it/s), simulated {}", stats.iteration, stats.ips,
                    Log::Time::from(stats.simulated_elapsed_s));
        }
    }
    if (sim.get_state() == Simulation::State::RUNNING) {
        sim.pause();
    }
    Log::debug("Sim done: [{}]", sw);
}
