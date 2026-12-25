#include "Controller/Loops.hpp"

#include <cfloat>
#include <chrono>
#include <cmath>
#include <string>
#include <thread>

#include "Constants/Constants.hpp"
#include "Controller/Controller.hpp"
#include "Logger/Logger.hpp"
#include "Logger/Time.hpp"
#include "StopWatch/StopWatch.hpp"
#include "Ui/Widgets.hpp"


// A signal handler may only use lock-free atomics, and not volatile std::sig_atomic_t from another
// thread, which it may run on
static_assert(std::atomic<bool>::is_always_lock_free);
std::atomic<bool> Loops::sigint_flag = false;

namespace {
const StopWatch since_program_start;

// The frame's input, asked once a frame: each question is a round trip to the X server, ~30 us
FrameInput frame_input(const sf::RenderWindow& window) {
    return {.time_s = since_program_start.duration<std::chrono::duration<double>>().count(),
            .cursor = sf::Mouse::getPosition(window)};
}

bool shift_held() {
    return sf::Keyboard::isKeyPressed(sf::Keyboard::Key::LShift)
           || sf::Keyboard::isKeyPressed(sf::Keyboard::Key::RShift);
}

// The cursor shows what a drag of the view does: four arrows while turning or looking around, a
// cross while panning, and else it is an arrow
void show_drag(sf::RenderWindow& window, std::optional<CameraRig::ViewDrag> drag) {
    using Type = sf::Cursor::Type;
    static const std::optional arrow = sf::Cursor::createFromSystem(Type::Arrow);
    static const std::optional turn = sf::Cursor::createFromSystem(Type::SizeAll);
    static const std::optional pan = sf::Cursor::createFromSystem(Type::Cross);
    const std::optional<sf::Cursor>& cursor = !drag                               ? arrow
                                              : *drag == CameraRig::ViewDrag::PAN ? pan
                                                                                  : turn;
    if (cursor) {
        window.setMouseCursor(*cursor);
    }
    else {
        Log::warning("Failed to create the {} cursor",
                !drag ? "default" : *drag == CameraRig::ViewDrag::PAN ? "cross" : "size-all");
    }
}

// Passes the window's events to `handle`. False once the window is closed: there is nothing to
// draw on then.
template <typename Handle>
bool handle_events(sf::RenderWindow& window, Handle handle) {
    while (const std::optional event = window.pollEvent()) {
        if (event->is<sf::Event::Closed>()) {
            window.close();
            Log::info("Closed window");
            return false;
        }
        handle(*event);
    }
    return true;
}
}  // namespace


std::optional<std::filesystem::path> Loops::run(sf::RenderWindow& window, Session& session,
        Ui::Context& ui, Hub::ScenarioHub& hub) {
    const Config::Graphics& cfg = session.cfg.graphics;
    window.setFramerateLimit(cfg.fps);
    window.setVerticalSyncEnabled(cfg.vsync_enabled);
    Controller controller(session, ui, hub);
    Simulation& sim = *session.sim;
    const StopWatch sw;
    sim.run();
    std::optional<CameraRig::ViewDrag> shown_drag;
    std::optional<std::filesystem::path> next;
    while (!next && !sim.is_finished() && !sigint_flag && window.isOpen()) {
        controller.set_input(frame_input(window));
        const bool open = handle_events(window, [&controller](const sf::Event& event) {
            controller.handle_event(event,
                    event.is<sf::Event::MouseButtonPressed>() && shift_held());
        });
        if (!open) {
            break;
        }
        if (const auto drag = session.graphics->grabbed_view(); drag != shown_drag) {
            show_drag(window, drag);
            shown_drag = drag;
        }
        next = controller.draw_frame();
        window.display();
    }
    // Also joins the threads of a finished simulation
    if (sim.get_state() == Simulation::State::RUNNING) {
        sim.pause();
    }
    Log::debug("Sim done: [{}]", sw);
    return next;
}

std::optional<std::filesystem::path> Loops::run_hub(sf::RenderWindow& window, Ui::Context& ui,
        Hub::ScenarioHub& hub) {
    window.setFramerateLimit(Constants::Ui::HUB_FPS);  // until a scenario sets its own
    std::optional<std::filesystem::path> picked;
    while (!picked && !sigint_flag && window.isOpen()) {
        const FrameInput input = frame_input(window);
        const bool open = handle_events(window, [&window, &ui](const sf::Event& event) {
            ui.process_event(event);
            if (const auto* resized = event.getIf<sf::Event::Resized>()) {
                window.setView(sf::View(sf::FloatRect({0.f, 0.f}, sf::Vector2f(resized->size))));
            }
        });
        if (!open) {
            break;
        }
        hub.poll();
        ui.new_frame(input.cursor, input.time_s);
        window.clear(Constants::Graphics::BG_COLOR);
        picked = hub.draw(window.getSize(), std::nullopt);
        ui.render();
        window.display();
    }
    return picked;
}

void Loops::show_loading(sf::RenderWindow& window, Ui::Context& ui,
        const std::filesystem::path& config_path) {
    const std::string text = fmt::format("Loading {}…", config_path.stem().string());
    ImFont* font = Ui::fonts().heading;
    const ImVec2 size = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.f, text.c_str());
    const sf::Vector2f window_size(window.getSize());
    const FrameInput input = frame_input(window);
    ui.new_frame(input.cursor, input.time_s);
    window.clear(Constants::Graphics::BG_COLOR);
    const ImVec2 pos(std::round((window_size.x - size.x) / 2.f),
            std::round((window_size.y - size.y) / 2.f));
    ImGui::GetForegroundDrawList()->AddText(font, font->FontSize, pos,
            Ui::u32(Constants::Ui::TEXT), text.c_str());
    ui.render();
    window.display();
}

void Loops::run_headless(Simulation& sim) {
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
