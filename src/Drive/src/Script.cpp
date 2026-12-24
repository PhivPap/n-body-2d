#include "Drive/Script.hpp"

#include <algorithm>
#include <charconv>
#include <csignal>
#include <cstdio>
#include <memory>
#include <numbers>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "Constants/Constants.hpp"
#include "fmt/format.h"
#include "fmt/std.h"


namespace Drive {
namespace {
using json = nlohmann::ordered_json;
using Args = std::vector<std::string>;
constexpr double DEG = std::numbers::pi / 180.0;

template <typename... T>
[[noreturn]] void fail(fmt::format_string<T...> text, T&&... args) {
    throw std::runtime_error(fmt::format(text, std::forward<T>(args)...));
}

template <typename T>
T number(std::string_view text) {
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc() || end != text.data() + text.size()) {
        fail("`{}` isn't {}", text,
                std::is_floating_point_v<T> ? "a number"
                : std::is_signed_v<T>       ? "a whole number"
                                            : "a count");
    }
    return value;
}

double number_in(std::string_view text, Range<double> range) {
    const double value = number<double>(text);
    if (!(value >= range.first && value <= range.second)) {
        fail("{} isn't within {:g} to {:g}", text, range.first, range.second);
    }
    return value;
}

sf::Vector2i position(const std::string& x, const std::string& y) {
    return {number<int>(x), number<int>(y)};
}

sf::Mouse::Button button(std::string_view name) {
    if (name == "left") {
        return sf::Mouse::Button::Left;
    }
    if (name == "middle") {
        return sf::Mouse::Button::Middle;
    }
    if (name == "right") {
        return sf::Mouse::Button::Right;
    }
    fail("`{}` isn't left, middle or right", name);
}

json vector(const sf::Vector3<double>& v) {
    return {v.x, v.y, v.z};
}

std::string_view projection_name(Projection::Kind kind) {
    using ConfigProjection = Config::Graphics::Camera::Projection;
    return Config::Graphics::Camera::projection_to_string(kind == Projection::Kind::PERSPECTIVE
                    ? ConfigProjection::PERSPECTIVE
                    : ConfigProjection::ORTHOGRAPHIC);
}

json view_json(const Camera::View& view) {
    return {{"projection", projection_name(view.kind)}, {"target_m", vector(view.target)},
            {"distance_m", view.distance_m}, {"yaw_deg", view.yaw_rad / DEG},
            {"pitch_deg", view.pitch_rad / DEG}, {"roll_deg", view.roll_rad / DEG},
            {"fov_deg", view.fov_rad / DEG}};
}

// The first of many bodies' ids, and how many they are
json ids_json(const std::vector<std::string>& ids) {
    constexpr size_t IDS_MAX = 100;
    if (ids.size() <= IDS_MAX) {
        return ids;
    }
    json some = std::vector(ids.begin(), ids.begin() + IDS_MAX);
    some.push_back(fmt::format("... {} in all", ids.size()));
    return some;
}

json state_json(const ViewState& s) {
    json bodies = json::array();
    for (const ViewState::SizedBody& body : s.sized_bodies) {
        bodies.push_back({{"id", body.id}, {"window_px", {body.window_px.x, body.window_px.y}},
                {"depth_m", body.depth_m},
                {"look", body.look == Disc::Look::POINT  ? "point"
                         : body.look == Disc::Look::DISC ? "disc"
                                                         : "inside"},
                {"radius_px", body.radius_px}});
    }
    return {{"frame", s.frame}, {"window_px", {s.window_px.x, s.window_px.y}},
            {"view", view_json(s.view)}, {"flying", s.flying}, {"going", s.going},
            {"trail_resets", s.trail_resets}, {"paused", s.paused},
            {"selected", ids_json(s.selected)}, {"followed", ids_json(s.followed)},
            {"tracked", ids_json(s.tracked)}, {"hovered", s.hovered}, {"finding", s.finding},
            {"white_point", s.white_point}, {"exposure_locked", s.exposure_locked},
            {"exposure_ev", s.exposure_ev}, {"stretch_steps", s.stretch_steps},
            {"body_diameter_px", s.body_diameter_px}, {"trails_fade_s", s.trails_fade_s},
            {"trails_frame", Config::Graphics::trails_frame_to_string(s.trails_frame)},
            {"color_mode", Config::Graphics::color_mode_to_string(s.color_mode)},
            {"grid", s.grid}, {"labels", s.labels}, {"named_orbits", s.named_orbits},
            {"mass_sizes", s.mass_sizes}, {"selection_highlight", s.selection_highlight},
            {"selection_center_of_mass", s.selection_center_of_mass},
            {"selection_orbit", s.selection_orbit}, {"bloom", s.bloom}, {"sunlit", s.sunlit},
            {"commands_panel", s.commands_panel}, {"config_panel", s.config_panel},
            {"stats_panel", s.stats_panel}, {"messages_panel", s.messages_panel},
            {"inspector_panel", s.inspector_panel}, {"legend_panel", s.legend_panel},
            {"hidden_groups", s.hidden_groups}, {"messages", s.messages}, {"discs", s.discs},
            {"world_trail_lines", s.world_trail_lines}, {"bodies", bodies}};
}

// The program that a recording's frames go to. While there is one, SIGPIPE is ignored: writing to a
// program that ended fails, and doesn't end this one.
class Recorder {
public:
    explicit Recorder(const std::string& command)
            : sigpipe(std::signal(SIGPIPE, SIG_IGN)), pipe(popen(command.c_str(), "w")) {
        if (!pipe) {
            std::signal(SIGPIPE, sigpipe);
            fail("failed to start `{}`", command);
        }
    }
    ~Recorder() {
        if (pipe) {
            pclose(pipe);
        }
        std::signal(SIGPIPE, sigpipe);
    }
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;
    void write(const sf::Image& image) {
        const size_t pixels = size_t{image.getSize().x} * image.getSize().y;
        if (std::fwrite(image.getPixelsPtr(), 4, pixels, pipe) != pixels) {
            fail("the recording's program ended early");
        }
    }
    // Waits for it to end
    void finish() {
        if (const int status = pclose(std::exchange(pipe, nullptr)); status != 0) {
            fail("the recording's program failed (status {})", status);
        }
    }

private:
    void (*const sigpipe)(int);  // its handler before
    std::FILE* pipe;
};

struct Runner {
    App& app;
    const std::filesystem::path out_dir;
    const std::function<void(const json&)>& report;
    std::optional<Recorder> recorder{};

    void stop_recording() {
        if (recorder) {
            app.on_frame = nullptr;
            recorder->finish();
            recorder.reset();
        }
    }
};

// "1.5e11,0,0", or a body's id: where it is
sf::Vector3<double> target_position(const App& app, std::string_view text) {
    const size_t first = text.find(','), last = text.rfind(',');
    if (first != last && text.find(',', first + 1) == last) {
        return {number<double>(text.substr(0, first)),
                number<double>(text.substr(first + 1, last - first - 1)),
                number<double>(text.substr(last + 1))};
    }
    return app.bodies().pos(app.body(text));
}

void set_camera(Runner& runner, const Args& args) {
    using namespace Constants::Graphics;
    Camera::View view = runner.app.state().view;
    for (const std::string& arg : args) {
        const size_t equals = arg.find('=');
        const std::string_view key = std::string_view(arg).substr(0, equals);
        const std::string_view value =
                equals == std::string::npos ? "" : std::string_view(arg).substr(equals + 1);
        if (key == "target") {
            view.target = target_position(runner.app, value);
        }
        else if (key == "toward") {
            const size_t colon = value.rfind(':');
            if (colon == std::string_view::npos) {
                fail("toward=<id>:<share> needs a share");
            }
            view.target += number<double>(value.substr(colon + 1))
                           * (target_position(runner.app, value.substr(0, colon)) - view.target);
        }
        else if (key == "distance") {
            view.distance_m = number_in(value, CAMERA_DISTANCE_RANGE);
        }
        else if (key == "yaw") {
            view.yaw_rad = DEG * number<double>(value);
        }
        else if (key == "pitch") {
            view.pitch_rad = DEG * number_in(value, CAMERA_PITCH_DEG_RANGE);
        }
        else if (key == "roll") {
            view.roll_rad = DEG * number<double>(value);
        }
        else if (key == "fov") {
            view.fov_rad = DEG * number_in(value, CAMERA_FOV_DEG_RANGE);
        }
        else if (key == "projection") {
            Config::Graphics::Camera camera{};
            camera.projection_str = value;
            if (!camera.parse_projection()) {
                fail("`{}` isn't Perspective or Orthographic", value);
            }
            view.kind = camera.projection == Config::Graphics::Camera::Projection::PERSPECTIVE
                                ? Projection::Kind::PERSPECTIVE
                                : Projection::Kind::ORTHOGRAPHIC;
        }
        else {
            fail("the camera has no `{}`", key);
        }
    }
    runner.app.graphics().set_view(view);
}

void measure(Runner& runner, const Args& args) {
    const App::Speed s = runner.app.measure(number<double>(args[0]),
            args.size() > 1 ? std::optional(number<double>(args[1])) : std::nullopt);
    runner.report({{"measure", s.seconds}, {"frames", s.frames}, {"fps", s.fps},
            {"steps_per_s", s.steps_per_s},
            {"cpu_ms", {{"copy", s.copy_ms}, {"project", s.project_ms}, {"render", s.render_ms},
                               {"rest", s.rest_ms}, {"ui", s.ui_ms}, {"frame", s.frame_ms}}},
            {"gpu_ms", s.gpu_frame_ms}});
}

struct Command {
    std::string_view name;
    std::string_view arguments;  // as the help gives them: "[...]" may be left out
    std::string_view help;
    void (*run)(Runner&, const Args&);
    bool text = false;  // takes the rest of its line as one argument
};

const Command COMMANDS[] = {
        {"steps", "<n>", "simulation steps before each frame from now on (0 at first)",
                [](Runner& r, const Args& a) {
                    r.app.set_steps_per_frame(number<uint64_t>(a[0]));
                }},
        {"frames", "<n>", "draw n frames, 1/fps s apart",
                [](Runner& r, const Args& a) { r.app.draw_frames(number<uint32_t>(a[0])); }},
        {"advance", "<n>", "n steps without drawing",
                [](Runner& r, const Args& a) { r.app.advance(number<uint64_t>(a[0])); }},
        {"timestep", "<s>", "the simulation's timestep from the next step on",
                [](Runner& r, const Args& a) {
                    r.app.set_timestep(
                            number_in(a[0], Constants::Simulation::TIMESTEP_RANGE));
                }},
        {"key", "<chord>",
                "press and release a key, by its letter, digit or name, in any letter case: G, 7, "
                "F1, [, Up, Enter, Esc, Space, Tab, Backspace, Shift, Ctrl; or a chord: Ctrl+Up",
                [](Runner& r, const Args& a) { r.app.key(a[0]); }},
        {"down", "<key>", "press a key, and hold it",
                [](Runner& r, const Args& a) { r.app.key_down(a[0]); }},
        {"up", "<key>", "release it", [](Runner& r, const Args& a) { r.app.key_up(a[0]); }},
        {"type", "<text>",
                "type the rest of the line, of which the finder and the hub take a letter a frame",
                [](Runner& r, const Args& a) { r.app.type(a[0]); }, true},
        {"move", "<x> <y>", "move the cursor there, in window pixels",
                [](Runner& r, const Args& a) { r.app.move(position(a[0], a[1])); }},
        {"press", "<left|middle|right> <x> <y>", "press a mouse button there",
                [](Runner& r, const Args& a) {
                    r.app.press(button(a[0]), position(a[1], a[2]));
                }},
        {"release", "<button> <x> <y>", "release it there",
                [](Runner& r, const Args& a) {
                    r.app.release(button(a[0]), position(a[1], a[2]));
                }},
        {"click", "<button> <x> <y>",
                "both (on the hub, which sees the cursor a frame later: after a move and a frame)",
                [](Runner& r, const Args& a) {
                    r.app.press(button(a[0]), position(a[1], a[2]));
                    r.app.release(button(a[0]), position(a[1], a[2]));
                }},
        {"drag", "<button> <x0> <y0> <x1> <y1> <frames>",
                "press at the first, go to the second in as many frames, release there",
                [](Runner& r, const Args& a) {
                    r.app.drag(button(a[0]), position(a[1], a[2]), position(a[3], a[4]),
                            number<uint32_t>(a[5]));
                }},
        {"wheel", "<steps> <x> <y>", "turn the wheel there: up, or down below 0",
                [](Runner& r, const Args& a) {
                    r.app.wheel(number<int>(a[0]), position(a[1], a[2]));
                }},
        {"leave", "", "take the cursor out of the window, where it is at first",
                [](Runner& r, const Args&) { r.app.leave(); }},
        {"focus", "<lost|gained>", "the window's",
                [](Runner& r, const Args& a) {
                    if (a[0] == "lost") {
                        r.app.event(sf::Event::FocusLost());
                    }
                    else if (a[0] == "gained") {
                        r.app.event(sf::Event::FocusGained());
                    }
                    else {
                        fail("`{}` isn't lost or gained", a[0]);
                    }
                }},
        {"resize", "<width> <height>", "the window",
                [](Runner& r, const Args& a) {
                    r.app.resize({number<uint32_t>(a[0]), number<uint32_t>(a[1])});
                }},
        {"select", "<id>", "the body of that id, as a click on it does",
                [](Runner& r, const Args& a) {
                    r.app.graphics().select_body(r.app.body(a[0]));
                }, true},
        {"camera", "<key>=<value> ...",
                "the view, exactly, the rest of it as it is: target=<x,y,z|id> (m, or where a "
                "body is now), toward=<id>:<share> (the target, that share of the way to a body), "
                "distance (m), yaw, pitch, roll, fov (degrees), projection=<Perspective|"
                "Orthographic>. For a body that moves: advance, camera, then frames 1 at no steps",
                set_camera},
        {"exposure", "<ev>", "the exposure compensation, exactly",
                [](Runner& r, const Args& a) {
                    r.app.graphics().set_exposure(
                            number_in(a[0], Constants::Graphics::EXPOSURE_EV_RANGE));
                }},
        {"shot", "<name>", "the last frame, to <name>.png in --out",
                [](Runner& r, const Args& a) {
                    const std::filesystem::path path = r.out_dir / (a[0] + ".png");
                    if (!r.app.image().saveToFile(path)) {
                        fail("failed to write {}", path);
                    }
                }},
        {"state", "<name>",
                "a JSON line: the view, what is selected, followed, tracked and hovered, every "
                "toggle, the messages, and where the bodies with a radius are on screen",
                [](Runner& r, const Args& a) {
                    json state = {{"state", a[0]}, {"iteration", r.app.iteration()}};
                    state.update(state_json(r.app.state()));
                    state["hub_open"] = r.app.hub_is_open();
                    r.report(state);
                }},
        {"record", "<command>|off",
                "each frame from now on, as raw RGBA, to a shell command's stdin, or no more",
                [](Runner& r, const Args& a) {
                    r.stop_recording();
                    if (a[0] != "off") {
                        r.recorder.emplace(a[0]);
                        r.app.on_frame = [&r] { r.recorder->write(r.app.image()); };
                    }
                }, true},
        {"measure", "<seconds> [<fps>]",
                "let the simulation run and draw frames as fast as they come, or at most fps a "
                "second, in real time; a JSON line: FPS, steps/s and ms a frame of its parts on the "
                "CPU and of all of it on the GPU",
                measure}};

// How many arguments a command takes, at least and at most, from its help
std::pair<size_t, size_t> argument_counts(const Command& command) {
    size_t least = 0, most = 0;
    std::istringstream words{std::string(command.arguments)};
    for (std::string word; words >> word;) {
        if (word == "...") {
            return {least, std::string::npos};
        }
        most++;
        least += word[0] != '[';
    }
    return {least, most};
}

void run_line(Runner& runner, const std::string& line) {
    std::istringstream words(line);
    std::string name;
    if (!(words >> name) || name[0] == '#') {
        return;
    }
    const auto* command = std::ranges::find(COMMANDS, std::string_view(name), &Command::name);
    if (command == std::end(COMMANDS)) {
        fail("no such command");
    }
    Args args;
    if (command->text) {
        if (std::string rest; std::getline(words >> std::ws, rest)) {
            args.push_back(rest);
        }
    }
    else {
        for (std::string word; words >> word && word[0] != '#';) {
            args.push_back(word);
        }
    }
    const auto [least, most] = argument_counts(*command);
    if (args.size() < least || args.size() > most) {
        fail("takes {}", command->arguments.empty() ? "nothing" : command->arguments);
    }
    command->run(runner, args);
}
}  // namespace


std::string script_help() {
    std::string help = "A script has a command a line, and comments after a #, but where a command\n"
                       "takes the rest of its line (type, select, record). The same script draws\n"
                       "the same frames, but for the stats panel (F3), which shows how fast the\n"
                       "simulation goes.\n\n";
    for (const Command& command : COMMANDS) {
        help += fmt::format("  {}{}{}\n", command.name, command.arguments.empty() ? "" : " ",
                command.arguments);
        // Wrapped to 80 columns
        std::istringstream words{std::string(command.help)};
        std::string line = "     ";
        for (std::string word; words >> word;) {
            if (line.size() + 1 + word.size() > 80) {
                help += line + "\n";
                line = "     ";
            }
            line += " " + word;
        }
        help += line + "\n";
    }
    return help;
}

void run_script(App& app, std::istream& script, const std::string& name,
        const std::filesystem::path& out_dir, const std::function<void(const json&)>& report) {
    Runner runner{app, out_dir, report};
    int number = 0;
    std::string line;
    try {
        while (std::getline(script, line)) {
            number++;
            run_line(runner, line);
        }
        runner.stop_recording();
    }
    catch (const std::exception& e) {
        app.on_frame = nullptr;
        throw std::runtime_error(fmt::format("{}:{}: {}: {}", name, number, line, e.what()));
    }
}
}  // namespace Drive
