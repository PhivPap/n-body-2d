#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string_view>

#include "Config/Config.hpp"
#include "Controller/Controller.hpp"
#include "Drive/KeyNames.hpp"
#include "Graphics/FrameInput.hpp"
#include "Graphics/ViewState.hpp"
#include "Hub/ScenarioHub.hpp"
#include "SFML/Graphics/Image.hpp"
#include "SFML/Graphics/RenderTexture.hpp"
#include "SFML/Window/Context.hpp"
#include "SFML/Window/Event.hpp"
#include "SFML/Window/Window.hpp"
#include "Session/Session.hpp"
#include "Ui/Ui.hpp"


namespace Drive {
// The app without its window, for n-body-drive and the tests: a config's session with the app's own
// Controller, view, hub and Dear ImGui, drawn on a texture. Its user gives it the input, as the
// events that the window would, and draws its frames, each 1/fps after the last in the frames' time
// and after as many steps of the simulation as it says, however long they take. So the same calls
// draw the same frames, but for the stats panel, whose speeds go by the simulation's own clock.
//
// It needs a display, as OpenGL does here, but opens no window, which would wait for ever while the
// screen is locked, and it writes no output. Everything throws std::runtime_error when it fails.
class App {
public:
    // `size`: the window's, else the config's resolution
    explicit App(const std::filesystem::path& config, const Config::RealismOverrides& realism = {},
            std::optional<sf::Vector2u> size = std::nullopt, double fps = 60.0);
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // The steps before each frame from now on, 0 at first. A paused simulation makes none.
    void set_steps_per_frame(uint64_t steps);
    // That many steps, without drawing
    void advance(uint64_t steps);
    uint64_t iteration() const;
    void set_timestep(double timestep_s);

    // Draws frames, checking each for OpenGL errors. A config picked in the hub is the session of
    // the frames after that one, from its start.
    void draw_frames(uint32_t count = 1);
    std::function<void()> on_frame;  // called after each of them, if set
    sf::Image image() const;         // the last frame
    ViewState state();

    // The simulation and the frames, at `fps_max` at most, run freely for a while, as in the
    // window, the frames' time being real. Per frame, the CPU's time for the parts of
    // Graphics::Times (the rest of its frame in `rest_ms`), for the panels, the hub and Dear ImGui
    // (`ui_ms`), and for all of it; and the GPU's for all of it, which other work on the GPU, the
    // simulation's, lengthens.
    struct Speed {
        uint64_t frames;
        double seconds, fps, steps_per_s;
        double copy_ms, project_ms, render_ms, rest_ms, ui_ms, frame_ms;
        double gpu_frame_ms;
    };
    Speed measure(double seconds, std::optional<double> fps_max = std::nullopt);

    // Input. Keys by their names (KeyNames.hpp), which a modifier in a chord goes round:
    // "Ctrl+Up". A button is pressed and released where the cursor is moved to. Dear ImGui takes
    // the cursor at the next frame: draw one there before clicking on the hub.
    void event(const sf::Event& event);
    void key(std::string_view chord);  // pressed and released
    void key_down(std::string_view name);
    void key_up(std::string_view name);
    // Keys and characters, as on a keyboard, of which Dear ImGui takes a letter a frame
    void type(std::string_view text);
    void move(sf::Vector2i to);
    void leave();                      // the cursor, out of the window, where it is at first
    void press(sf::Mouse::Button button, sf::Vector2i at);
    void release(sf::Mouse::Button button, sf::Vector2i at);
    // From a press at `from` to a release at `to`, in as many frames
    void drag(sf::Mouse::Button button, sf::Vector2i from, sf::Vector2i to, uint32_t frames);
    void wheel(int steps, sf::Vector2i at);  // up, or down below 0: an event a step
    void resize(sf::Vector2u size);
    void perform(const Press& press);        // what a key does, without the key

    Graphics& graphics();
    const Bodies& bodies() const;
    uint32_t body(std::string_view id) const;  // its index
    bool hub_is_open() const;

private:
    // SFML aborts without a display: checked before its first context
    struct DisplayCheck {
        DisplayCheck();
    } display_check;
    sf::Context context;
    sf::RenderTexture target;
    sf::Window no_window;  // never created: what ImGui-SFML asks for one
    std::optional<Ui::Context> ui;
    Hub::ScenarioHub hub;
    std::optional<Session> session;
    std::optional<Controller> controller;
    const double frame_time_s;
    FrameInput input;
    bool cursor_left = false;
    bool alt = false, control = false, shift = false;  // held
    uint64_t steps_per_frame = 0;
    uint64_t target_iteration = 0;  // where the simulation waits

    void start(const std::filesystem::path& config, std::optional<sf::Vector2u> size);
    void stop();
    void go_to_target();
    std::optional<std::filesystem::path> draw();
    void key_event(Key key, bool down);
};
}  // namespace Drive
