#include "Drive/App.hpp"

#include <GL/gl.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ranges>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "StopWatch/StopWatch.hpp"
#include "Text/Text.hpp"
#include "fmt/format.h"


namespace Drive {
namespace {
double seconds(const StopWatch& sw) {
    return sw.duration<std::chrono::duration<double>>().count();
}

void check_gl() {
    if (const GLenum error = glGetError(); error != GL_NO_ERROR) {
        throw std::runtime_error(fmt::format("OpenGL error {:#06x}", error));
    }
}

// The GPU's time between begin() and end(), summed over frames: timestamps, each read FRAMES frames
// later, which also keeps the CPU at most that many frames ahead of the GPU, as a window's swaps do
class GpuTimer {
public:
    GpuTimer() {
        gen_queries(2 * FRAMES, queries.data());
    }
    ~GpuTimer() {
        delete_queries(2 * FRAMES, queries.data());
    }
    void begin() {
        if (frame >= FRAMES) {
            read(frame - FRAMES);
        }
        query_counter(queries[2 * (frame % FRAMES)], TIMESTAMP);
    }
    void end() {
        query_counter(queries[2 * (frame % FRAMES) + 1], TIMESTAMP);
        frame++;
    }
    // Of the frames so far, which it waits for
    double sum_s() {
        for (uint64_t k = frame - std::min(frame, FRAMES); k < frame; k++) {
            read(k);
        }
        return static_cast<double>(sum_ns) * 1e-9;
    }

private:
    static constexpr uint64_t FRAMES = 4;
    static constexpr GLenum TIMESTAMP = 0x8E28, QUERY_RESULT = 0x8866;

    // OpenGL 3.3's, which <GL/gl.h> doesn't declare
    template <typename F>
    static F load(const char* name) {
        const sf::GlFunctionPointer function = sf::Context::getFunction(name);
        if (!function) {
            throw std::runtime_error(fmt::format("No {}(): OpenGL 3.3 is needed", name));
        }
        return reinterpret_cast<F>(function);
    }

    void (*const gen_queries)(GLsizei, GLuint*) = load<decltype(gen_queries)>("glGenQueries");
    void (*const delete_queries)(GLsizei, const GLuint*) =
            load<decltype(delete_queries)>("glDeleteQueries");
    void (*const query_counter)(GLuint, GLenum) = load<decltype(query_counter)>("glQueryCounter");
    void (*const get_result)(GLuint, GLenum, uint64_t*) =
            load<decltype(get_result)>("glGetQueryObjectui64v");
    std::array<GLuint, 2 * FRAMES> queries{};
    uint64_t frame = 0;
    uint64_t sum_ns = 0;

    void read(uint64_t k) {
        uint64_t begin_ns = 0, end_ns = 0;
        get_result(queries[2 * (k % FRAMES)], QUERY_RESULT, &begin_ns);
        get_result(queries[2 * (k % FRAMES) + 1], QUERY_RESULT, &end_ns);
        sum_ns += end_ns - begin_ns;
    }
};
}  // namespace


App::DisplayCheck::DisplayCheck() {
    if (!std::getenv("DISPLAY")) {
        throw std::runtime_error("OpenGL needs a display: DISPLAY isn't set");
    }
}

App::App(const std::filesystem::path& config, const Config::RealismOverrides& realism,
        std::optional<sf::Vector2u> size, double fps)
        : hub(std::filesystem::canonical(config).parent_path()), frame_time_s(1.0 / fps) {
    const std::filesystem::path path = std::filesystem::canonical(config);
    if (!realism.empty()) {
        hub.choose_realism(path, realism);
    }
    start(path, size);
}

App::~App() {
    stop();
}

// As the app starts a session (main.cpp), but that its simulation waits at once
void App::start(const std::filesystem::path& config, std::optional<sf::Vector2u> size) {
    session.emplace(config, hub.realism(config));
    if (!ui) {
        const sf::Vector2u resolution(session->cfg.graphics.resolution);
        if (!target.resize(size.value_or(resolution))) {
            throw std::runtime_error("Failed to create a render texture");
        }
        ui.emplace(no_window, target);
    }
    session->create_graphics(target);
    controller.emplace(*session, *ui, hub);
    target_iteration = 0;
    session->sim->set_target(0);
    session->sim->run();
    go_to_target();
}

void App::stop() {
    controller.reset();
    if (session && session->sim->get_state() == Simulation::State::RUNNING) {
        session->sim->pause();
    }
    session.reset();
}

// Waits until the running simulation waits at the target, where it can't go once it finished
void App::go_to_target() {
    Simulation& sim = *session->sim;
    if (!sim.wait_for_target()) {
        sim.pause();
        sim.rethrow_error();
        throw std::runtime_error(fmt::format("The simulation finished: its config ends it at "
                                             "iteration {}", session->cfg.sim.iterations));
    }
}

void App::set_steps_per_frame(uint64_t steps) {
    steps_per_frame = steps;
}

void App::advance(uint64_t steps) {
    if (session->sim->get_state() == Simulation::State::PAUSED) {
        return;
    }
    target_iteration += steps;
    session->sim->set_target(target_iteration);
    go_to_target();
}

uint64_t App::iteration() const {
    return target_iteration;
}

void App::set_timestep(double timestep_s) {
    const double old_timestep_s = session->sim->get_timestep();
    session->sim->set_timestep(timestep_s);
    session->graphics->notify_timestep_changed(old_timestep_s, timestep_s);
}

std::optional<std::filesystem::path> App::draw() {
    controller->set_input(input);
    std::optional<std::filesystem::path> picked = controller->draw_frame();
    target.display();
    return picked;
}

void App::draw_frames(uint32_t count) {
    for (uint32_t k = 0; k < count; k++) {
        advance(steps_per_frame);
        input.time_s += frame_time_s;
        const std::optional<std::filesystem::path> picked = draw();
        check_gl();
        if (on_frame) {
            on_frame();
        }
        if (picked) {
            stop();
            start(*picked, std::nullopt);
        }
    }
}

// Opaque, as a window is: blending leaves less alpha under the panels
sf::Image App::image() const {
    const sf::Image image = target.getTexture().copyToImage();
    std::vector<uint8_t> pixels(image.getPixelsPtr(),
            image.getPixelsPtr() + size_t{4} * image.getSize().x * image.getSize().y);
    for (size_t k = 3; k < pixels.size(); k += 4) {
        pixels[k] = 255;
    }
    return sf::Image(image.getSize(), pixels.data());
}

ViewState App::state() {
    return session->graphics->state();
}

App::Speed App::measure(double seconds_max, std::optional<double> fps_max) {
    Simulation& sim = *session->sim;
    const uint64_t first_iteration = target_iteration;
    const double start_s = input.time_s;
    const Graphics::Times before = session->graphics->times();
    GpuTimer gpu;
    StopWatch frames_sw(StopWatch::State::PAUSED);
    uint64_t frames = 0;
    sim.set_target(std::nullopt);
    const StopWatch sw;
    while (seconds(sw) < seconds_max && !sim.is_finished()) {
        input.time_s = start_s + seconds(sw);
        gpu.begin();
        frames_sw.resume();
        draw();
        frames_sw.pause();
        gpu.end();
        glFlush();
        frames++;
        if (fps_max) {
            std::this_thread::sleep_for(
                    std::chrono::duration<double>(frames / *fps_max - seconds(sw)));
        }
    }
    const double elapsed_s = seconds(sw);
    sim.set_target(0);  // it waits where it is now
    if (sim.get_state() == Simulation::State::RUNNING) {
        go_to_target();
        target_iteration = sim.get_stats().iteration;
    }
    check_gl();
    const Graphics::Times& after = session->graphics->times();
    const auto per_frame_ms = [frames](double sum_s) {
        return 1e3 * sum_s / static_cast<double>(frames);
    };
    const auto part_ms = [&](StopWatch Graphics::Times::* part) {
        return per_frame_ms(seconds(after.*part) - seconds(before.*part));
    };
    using Times = Graphics::Times;
    Speed speed{.frames = frames, .seconds = elapsed_s,
            .fps = static_cast<double>(frames) / elapsed_s,
            .steps_per_s = static_cast<double>(target_iteration - first_iteration) / elapsed_s,
            .copy_ms = part_ms(&Times::copy), .project_ms = part_ms(&Times::project),
            .render_ms = part_ms(&Times::render), .rest_ms = part_ms(&Times::frame),
            .ui_ms = 0.0, .frame_ms = per_frame_ms(seconds(frames_sw)),
            .gpu_frame_ms = per_frame_ms(gpu.sum_s())};
    speed.ui_ms = speed.frame_ms - speed.rest_ms;
    speed.rest_ms -= speed.copy_ms + speed.project_ms + speed.render_ms;
    return speed;
}

void App::event(const sf::Event& event) {
    controller->set_input(input);
    controller->handle_event(event, shift);
}

void App::key_event(Key key, bool down) {
    using Scan = sf::Keyboard::Scan;
    if (key.scancode == Scan::LShift || key.scancode == Scan::RShift) {
        shift = down;
    }
    else if (key.scancode == Scan::LControl || key.scancode == Scan::RControl) {
        control = down;
    }
    else if (key.scancode == Scan::LAlt) {
        alt = down;
    }
    if (down) {
        event(sf::Event::KeyPressed{key.code, key.scancode, alt, control, shift, false});
    }
    else {
        event(sf::Event::KeyReleased{key.code, key.scancode, alt, control, shift, false});
    }
}

void App::key(std::string_view chord) {
    const std::vector<Key> keys = parse_chord(chord);
    for (const Key key : keys) {
        key_event(key, true);
    }
    for (const Key key : keys | std::views::reverse) {
        key_event(key, false);
    }
}

void App::key_down(std::string_view name) {
    key_event(parse_chord(name).back(), true);
}

void App::key_up(std::string_view name) {
    key_event(parse_chord(name).back(), false);
}

void App::type(std::string_view text) {
    for (const char32_t c : Text::from_utf8(text)) {
        const std::optional<Key> key = c == ' '  ? key_named("space")
                                       : c < 128 ? key_named(std::string(1, static_cast<char>(c)))
                                                 : std::nullopt;
        if (key) {
            key_event(*key, true);
        }
        event(sf::Event::TextEntered{c});
        if (key) {
            key_event(*key, false);
        }
    }
}

void App::move(sf::Vector2i to) {
    input.cursor = to;
    if (cursor_left) {
        cursor_left = false;
        event(sf::Event::MouseEntered());
    }
    event(sf::Event::MouseMoved{to});
}

void App::leave() {
    input.cursor = FrameInput().cursor;
    cursor_left = true;
    event(sf::Event::MouseLeft());
}

void App::press(sf::Mouse::Button button, sf::Vector2i at) {
    move(at);
    event(sf::Event::MouseButtonPressed{button, at});
}

void App::release(sf::Mouse::Button button, sf::Vector2i at) {
    move(at);
    event(sf::Event::MouseButtonReleased{button, at});
}

void App::drag(sf::Mouse::Button button, sf::Vector2i from, sf::Vector2i to, uint32_t frames) {
    press(button, from);
    for (uint32_t k = 1; k <= frames; k++) {
        const sf::Vector2f way = static_cast<float>(k) / static_cast<float>(frames)
                                 * sf::Vector2f(to - from);
        move(from + sf::Vector2i(static_cast<int>(std::lround(way.x)),
                            static_cast<int>(std::lround(way.y))));
        draw_frames();
    }
    release(button, to);
}

void App::wheel(int steps, sf::Vector2i at) {
    move(at);
    for (int k = 0; k < std::abs(steps); k++) {
        event(sf::Event::MouseWheelScrolled{sf::Mouse::Wheel::Vertical, steps > 0 ? 1.f : -1.f,
                at});
    }
}

void App::resize(sf::Vector2u size) {
    const sf::View view = target.getView();
    if (size.x == 0 || size.y == 0 || !target.resize(size)) {
        throw std::runtime_error(fmt::format("Failed to resize to {}x{}", size.x, size.y));
    }
    target.setView(view);  // as a window keeps its own, until the app sets another
    event(sf::Event::Resized{size});
}

void App::perform(const Press& press) {
    controller->set_input(input);
    controller->perform(press);
}

Graphics& App::graphics() {
    return *session->graphics;
}

const Bodies& App::bodies() const {
    return session->bodies;
}

uint32_t App::body(std::string_view id) const {
    for (uint32_t k = 0; k < session->bodies.n; k++) {
        if (session->bodies.id(k) == id) {
            return k;
        }
    }
    throw std::runtime_error(fmt::format("no body is called `{}`", id));
}

bool App::hub_is_open() const {
    return hub.is_open();
}
}  // namespace Drive
