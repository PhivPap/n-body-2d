#include "Controller/Controller.hpp"

#include <cfloat>
#include <cmath>
#include <csignal>
#include <unistd.h>

#include "Constants/Constants.hpp"
#include "Logger/Logger.hpp"
#include "Logger/Time.hpp"
#include "Ui/Widgets.hpp"


// A signal handler may only use lock-free atomics, and not volatile std::sig_atomic_t from another
// thread, which it may run on
static_assert(std::atomic<bool>::is_always_lock_free);
std::atomic<bool> Controller::sigint_flag = false;

namespace {
// The keys free flight takes over: W, S, A, D, Q and E, and Shift, whose state is kept whether it
// is on or not
std::optional<Flight::Key> flight_key(sf::Keyboard::Scancode code) {
    using Scan = sf::Keyboard::Scan;
    switch (code) {
    case Scan::W:
        return Flight::Key::FORWARD;
    case Scan::S:
        return Flight::Key::BACK;
    case Scan::A:
        return Flight::Key::LEFT;
    case Scan::D:
        return Flight::Key::RIGHT;
    case Scan::Q:
        return Flight::Key::DOWN;
    case Scan::E:
        return Flight::Key::UP;
    case Scan::LShift:
    case Scan::RShift:
        return Flight::Key::FAST;
    default:
        return std::nullopt;
    }
}
}  // namespace

Controller::Controller(const Config& cfg, Simulation& sim, Graphics& graphics, Ui::Context& ui,
        Hub::ScenarioHub& hub, const std::filesystem::path& config_path,
        std::optional<Hub::ScenarioInfo> scenario)
        : sim(sim), graphics(graphics), ui(ui), hub(hub), config_path(config_path),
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
// would miss what the window doesn't see.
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
            else if (const auto key = flight_key(key_released->scancode)) {
                graphics.set_flight_key(*key, false);
            }
        }
        else if (const auto* key_pressed = event->getIf<sf::Event::KeyPressed>()) {
            if (key_pressed->scancode == sf::Keyboard::Scan::Escape) {
                hub.is_open() ? hub.close() : hub.open(config_path);
                continue;
            }
            if (hub.is_open()) {
                continue;  // typed into the hub
            }
            if (const auto key = flight_key(key_pressed->scancode);
                    key && (*key == Flight::Key::FAST || graphics.is_flying())) {
                graphics.set_flight_key(*key, true);
                continue;
            }
            switch (key_pressed->scancode) {
            case sf::Keyboard::Scan::Tab:
                if (!tab_held) {
                    graphics.toggle_flight();
                }
                tab_held = true;
                break;
            case sf::Keyboard::Scan::Space:
                if (sim.get_state() == Simulation::State::PAUSED) {
                    sim.run();
                    graphics.notify_resumed();
                }
                else {
                    sim.pause();
                    graphics.notify_paused();
                }
                break;
            case sf::Keyboard::Scan::G:
                graphics.toggle_grid();
                break;
            case sf::Keyboard::Scan::S:
                graphics.toggle_selection_show();
                break;
            case sf::Keyboard::Scan::D:
                graphics.toggle_selection_show_center_of_mass();
                break;
            case sf::Keyboard::Scan::F:
                key_pressed->shift ? graphics.toggle_trails_frame()
                                   : graphics.toggle_follow_selected();
                break;
            case sf::Keyboard::Scan::C:
                key_pressed->shift ? graphics.frame_selection()
                                   : graphics.center_on_selection_center_of_mass();
                break;
            case sf::Keyboard::Scan::P:
                graphics.toggle_projection();
                break;
            case sf::Keyboard::Scan::R:
                graphics.reset_view();
                break;
            case sf::Keyboard::Scan::T:
                graphics.top_view();
                break;
            case sf::Keyboard::Scan::O:
                graphics.toggle_selection_orbit();
                break;
            case sf::Keyboard::Scan::A:
                graphics.toggle_named_orbits();
                break;
            case sf::Keyboard::Scan::L:
                graphics.toggle_labels();
                break;
            case sf::Keyboard::Scan::M:
                graphics.toggle_mass_scaled_markers();
                break;
            case sf::Keyboard::Scan::V:
                graphics.cycle_color_mode();
                break;
            case sf::Keyboard::Scan::E:
                graphics.toggle_exposure_lock();
                break;
            case sf::Keyboard::Scan::LBracket:
                graphics.exposure_decrease();
                break;
            case sf::Keyboard::Scan::RBracket:
                graphics.exposure_increase();
                break;
            case sf::Keyboard::Scan::B:
                graphics.toggle_bloom();
                break;
            case sf::Keyboard::Scan::Num1:
            case sf::Keyboard::Scan::Num2:
            case sf::Keyboard::Scan::Num3:
            case sf::Keyboard::Scan::Num4:
            case sf::Keyboard::Scan::Num5:
            case sf::Keyboard::Scan::Num6:
            case sf::Keyboard::Scan::Num7:
            case sf::Keyboard::Scan::Num8:
            case sf::Keyboard::Scan::Num9: {
                // Legend rows: Num1 to Num9 are in sequence
                const auto row = static_cast<uint32_t>(key_pressed->scancode)
                                 - static_cast<uint32_t>(sf::Keyboard::Scan::Num1);
                key_pressed->shift ? graphics.solo_group(row) : graphics.toggle_group(row);
                break;
            }
            case sf::Keyboard::Scan::Num0:
                graphics.show_all_groups();
                break;
            case sf::Keyboard::Scan::Left:
                key_pressed->control ? graphics.trails_length_decrease() : timestep_decrease();
                break;
            case sf::Keyboard::Scan::Right:
                key_pressed->control ? graphics.trails_length_increase() : timestep_increase();
                break;
            case sf::Keyboard::Scan::Up:
                key_pressed->control ? graphics.stretch_increase()
                : key_pressed->shift ? graphics.depth_cue_increase()
                                     : graphics.body_size_increase();
                break;
            case sf::Keyboard::Scan::Down:
                key_pressed->control ? graphics.stretch_decrease()
                : key_pressed->shift ? graphics.depth_cue_decrease()
                                     : graphics.body_size_decrease();
                break;
            case sf::Keyboard::Scan::F1:
                graphics.toggle_commands_panel();
                break;
            case sf::Keyboard::Scan::F2:
                graphics.toggle_config_panel();
                break;
            case sf::Keyboard::Scan::F3:
                graphics.toggle_stats_panel();
                break;
            case sf::Keyboard::Scan::F4:
                graphics.toggle_action_log_panel();
                break;
            case sf::Keyboard::Scan::F5:
                graphics.toggle_inspector_panel();
                break;
            case sf::Keyboard::Scan::F6:
                graphics.toggle_legend_panel();
                break;
            default:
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
    auto new_timestep = timestep * Constants::Simulation::TIMESTEP_CHANGE_FACTOR;
    if (new_timestep > Constants::Simulation::TIMESTEP_RANGE.second) {
        Log::warning("Reached maximum timestep, cannot accelerate further");
        new_timestep = Constants::Simulation::TIMESTEP_RANGE.second;
    }
    if (new_timestep != timestep) {
        sim.set_timestep(new_timestep);
        graphics.notify_timestep_changed(timestep, new_timestep);
    }
}

void Controller::timestep_decrease() {
    const double timestep = sim.get_timestep();
    auto new_timestep = timestep / Constants::Simulation::TIMESTEP_CHANGE_FACTOR;
    if (new_timestep < Constants::Simulation::TIMESTEP_RANGE.first) {
        Log::warning("Reached minimum timestep, cannot decelerate further");
        new_timestep = Constants::Simulation::TIMESTEP_RANGE.first;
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
