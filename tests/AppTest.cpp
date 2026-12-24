#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>
#include <numbers>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "Check.hpp"
#include "Constants/Constants.hpp"
#include "Drive/App.hpp"
#include "Drive/Script.hpp"
#include "Logger/Logger.hpp"
#include "Render/HdrRenderer.hpp"
#include "TempDir.hpp"

using namespace Constants::Graphics;
using Drive::App;
using Keys::Action;
using json = nlohmann::ordered_json;
using Vec = sf::Vector3<double>;
using Ids = std::vector<std::string>;
namespace fs = std::filesystem;


namespace {
constexpr sf::Vector2u SIZE(960, 540);
constexpr sf::Vector2i CENTRE(480, 270);
constexpr auto LEFT = sf::Mouse::Button::Left, MIDDLE = sf::Mouse::Button::Middle,
               RIGHT = sf::Mouse::Button::Right;
constexpr uint32_t GO_TO_FRAMES = 31;  // GO_TO_TIME at 60 frames a second, and one more
constexpr uint32_t REST_FRAMES = 30;   // what is left of a drag, or a flight, is over

// The scenarios, in a folder of their own, which the hub lists
struct Scenarios {
    const TempDir dir;
    const fs::path solar = dir.path / "solar.json";    // the committed Solar System
    const fs::path eight = dir.path / "eight.json";    // three suns on a figure-eight in a ring
    const fs::path another = dir.path / "another.json";  // the same but for its name

    explicit Scenarios(const fs::path& solar_system) {
        json config = json::parse(std::ifstream(solar_system));
        config["IO"]["universe_infile"] =
                fs::absolute(solar_system).replace_extension(".csv").string();
        config["IO"]["echo_config"] = false;
        std::ofstream(solar) << config;

        // Its unit of length and of time, that of G M = L^3 / T^2
        constexpr double SUN_KG = 2e30, L = 1.5e11;
        const double T = std::sqrt(L * L * L / (Constants::Simulation::G * SUN_KG)), V = L / T;
        std::ofstream csv(dir.path / "eight.csv");
        csv << "id,mass,x,y,z,vel_x,vel_y,vel_z\n";
        const auto body = [&csv](const std::string& id, double mass, Vec at, Vec velocity) {
            csv << fmt::format("{},{},{},{},{},{},{},{}\n", id, mass, at.x, at.y, at.z,
                    velocity.x, velocity.y, velocity.z);
        };
        const Vec at = L * Vec(0.97000436, -0.24308753, 0.0);
        const Vec velocity = V * Vec(0.466203685, 0.43236573, 0.0);
        body("alpha", SUN_KG, at, velocity);
        body("beta", SUN_KG, -at, velocity);
        body("gamma", SUN_KG, {}, -2.0 * velocity);
        for (int k = 0; k < 120; k++) {  // around all three, half of them each population
            const double phi = 2.0 * std::numbers::pi * k / 120.0, r = (2.5 + 0.1 * (k % 7)) * L;
            const double v = std::sqrt(3.0 * L / r) * V;
            body(fmt::format("{}-{}", k % 2 ? "ring" : "dust", k / 2), 0.0,
                    {r * std::cos(phi), r * std::sin(phi), 0.0},
                    {-v * std::sin(phi), v * std::cos(phi), 0.0});
        }
        config["IO"]["universe_infile"] = "eight.csv";
        config["Simulation"]["timestep"] = T / 500.0;
        config["Graphics"]["camera"]["distance_m"] = 10.0 * L;
        config["Graphics"]["render"]["groups"] = {{"ring",
                {{"color", "#c0b090"}, {"brightness", 1.0}, {"radius_m", 0.01 * L},
                        {"albedo", 0.5}}}};
        config["Bodies"] = json::object();
        config["Scenario"] = {{"name", "eight"}, {"description", "Three suns."}, {"tips", {"No."}},
                {"timestep_max_s", T / 500.0}};
        std::ofstream(eight) << config;
        std::ofstream(another) << config;
    }
};

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

double radians(double degrees) {
    return degrees * std::numbers::pi / 180.0;
}

Vec position(const App& app, const std::string& id) {
    return app.bodies().pos(app.body(id));
}

Vec eye(const Camera::View& v) {
    return v.target
           + v.distance_m
                     * Vec(std::cos(v.pitch_rad) * std::cos(v.yaw_rad),
                             std::cos(v.pitch_rad) * std::sin(v.yaw_rad), std::sin(v.pitch_rad));
}

std::string last_message(const ViewState& state) {
    return state.messages.empty() ? "" : state.messages.back();
}

sf::Vector2f window_position(const ViewState& state, const std::string& id) {
    const auto body = std::ranges::find(state.sized_bodies, id, &ViewState::SizedBody::id);
    return body != state.sized_bodies.end() ? body->window_px : sf::Vector2f(-1.f, -1.f);
}

sf::Vector2i pixel(sf::Vector2f at) {
    return sf::Vector2i(static_cast<int>(std::lround(at.x)), static_cast<int>(std::lround(at.y)));
}

// Where nothing is drawn: far from every body with a radius (in the Solar System, all of them)
sf::Vector2i empty_place(const ViewState& state) {
    for (sf::Vector2i at(40, 40); at.x < static_cast<int>(SIZE.x); at.x += 40) {
        if (std::ranges::all_of(state.sized_bodies, [&](const ViewState::SizedBody& body) {
                return (body.window_px - sf::Vector2f(at)).length() > 40.0 + body.radius_px;
            })) {
            return at;
        }
    }
    CHECK(!"an empty place on the window's top");
    return {40, 40};
}

// How far apart two frames' most different channel is
int difference(const sf::Image& a, const sf::Image& b) {
    if (a.getSize() != b.getSize()) {
        return 256;
    }
    int most = 0;
    const uint8_t *x = a.getPixelsPtr(), *y = b.getPixelsPtr();
    for (size_t k = 0; k < size_t{4} * a.getSize().x * a.getSize().y; k++) {
        most = std::max(most, std::abs(x[k] - y[k]));
    }
    return most;
}

// Every key's action, each drawn (App::draw_frames() checks each frame for OpenGL errors): the
// toggles there and back, what each of the others changes, and nothing else of the view
void test_actions(const fs::path& config, const std::string& selected) {
    const std::map<Action, bool ViewState::*> toggles = {{Action::PAUSE, &ViewState::paused},
            {Action::FLIGHT, &ViewState::flying}, {Action::FIND, &ViewState::finding},
            {Action::GRID, &ViewState::grid},
            {Action::SELECTION_HIGHLIGHT, &ViewState::selection_highlight},
            {Action::SELECTION_CENTER_OF_MASS, &ViewState::selection_center_of_mass},
            {Action::SELECTION_ORBIT, &ViewState::selection_orbit},
            {Action::NAMED_ORBITS, &ViewState::named_orbits}, {Action::LABELS, &ViewState::labels},
            {Action::MASS_SIZES, &ViewState::mass_sizes},
            {Action::EXPOSURE_LOCK, &ViewState::exposure_locked},
            {Action::BLOOM, &ViewState::bloom}, {Action::LIGHT, &ViewState::sunlit},
            {Action::COMMANDS_PANEL, &ViewState::commands_panel},
            {Action::CONFIG_PANEL, &ViewState::config_panel},
            {Action::STATS_PANEL, &ViewState::stats_panel},
            {Action::ACTION_LOG_PANEL, &ViewState::messages_panel},
            {Action::INSPECTOR_PANEL, &ViewState::inspector_panel},
            {Action::LEGEND_PANEL, &ViewState::legend_panel}};
    App app(config, {}, SIZE);
    app.set_steps_per_frame(20);
    app.draw_frames(3);
    app.graphics().select_body(app.body(selected));
    app.draw_frames();
    const auto after = [&app](Action action, uint32_t row = 0) {
        app.perform({action, row});
        app.draw_frames(2);
        return app.state();
    };
    std::set<Action> done;
    for (const auto& [action, field] : toggles) {
        const bool before = app.state().*field;
        CHECK(after(action).*field == !before);
        // The finder keeps the keys: Esc closes it, a click beside it, or a pick
        CHECK(after(action == Action::FIND ? Action::HUB : action).*field == before);
        done.insert(action);
    }
    const auto check = [&](Action action, auto changed) {
        const ViewState before = app.state(), now = after(action);
        CHECK(changed(before, now));
        if (!changed(before, now)) {
            fmt::println("  action {}", static_cast<int>(action));
        }
        done.insert(action);
    };
    using State = const ViewState&;
    const auto ev = [](State s) { return s.exposure_ev; };
    check(Action::EXPOSURE_UP, [&](State a, State b) { return ev(b) == ev(a) + EXPOSURE_EV_STEP; });
    check(Action::EXPOSURE_DOWN,
            [&](State a, State b) { return ev(b) == ev(a) - EXPOSURE_EV_STEP; });
    check(Action::STRETCH_UP,
            [](State a, State b) { return b.stretch_steps == a.stretch_steps + 1; });
    check(Action::STRETCH_DOWN,
            [](State a, State b) { return b.stretch_steps == a.stretch_steps - 1; });
    check(Action::BODY_SIZE_UP,
            [](State a, State b) { return b.body_diameter_px == a.body_diameter_px + 1; });
    check(Action::BODY_SIZE_DOWN,
            [](State a, State b) { return b.body_diameter_px == a.body_diameter_px - 1; });
    check(Action::TRAILS_LONGER, [](State a, State b) {
        return std::abs(b.trails_fade_s - a.trails_fade_s - 0.1) < 1e-9;
    });
    check(Action::TRAILS_SHORTER, [](State a, State b) {
        return std::abs(b.trails_fade_s - a.trails_fade_s + 0.1) < 1e-9;
    });
    check(Action::TIMESTEP_DOWN, [](State, State b) { return last_message(b).starts_with("Dt"); });
    check(Action::TIMESTEP_UP, [](State, State b) { return last_message(b).starts_with("Dt"); });
    for (int mode = 0; mode < 5; mode++) {  // and round to the first
        check(Action::COLOR_MODE, [](State a, State b) {
            return static_cast<int>(b.color_mode) == (static_cast<int>(a.color_mode) + 1) % 5;
        });
    }
    check(Action::PROJECTION, [](State a, State b) {
        return b.view.kind != a.view.kind && b.view.distance_m == a.view.distance_m;
    });
    check(Action::PROJECTION, [](State a, State b) { return b.view.kind != a.view.kind; });
    check(Action::TOP_VIEW, [](State a, State b) {
        return b.view.pitch_rad == radians(90.0) && b.view.yaw_rad == a.view.yaw_rad;
    });
    check(Action::TRACK, [&](State, State b) { return b.tracked == Ids{selected}; });
    check(Action::FOLLOW, [&](State, State b) { return b.followed == Ids{selected}; });
    for (int frame = 0; frame < 2; frame++) {
        check(Action::TRAILS_FRAME,
                [](State a, State b) { return b.trails_frame != a.trails_frame; });
    }
    check(Action::RESET_VIEW, [](State, State b) {
        return b.followed.empty() && b.tracked.empty() && b.view.pitch_rad == radians(30.0);
    });
    check(Action::CENTER, [&](State, State b) { return b.going && b.followed == Ids{selected}; });
    check(Action::FRAME, [](State, State b) { return b.going; });

    // The legend's groups, if it has any: the figure-eight's particles
    const bool legend = config.stem() == "eight";
    check(Action::TOGGLE_GROUP, [&](State, State b) { return b.hidden_groups.size() == legend; });
    check(Action::ALL_GROUPS, [&](State, State b) { return b.hidden_groups.empty(); });
    check(Action::SOLO_GROUP, [&](State, State b) { return b.hidden_groups.empty() != legend; });
    app.perform({Action::ALL_GROUPS});

    CHECK(!app.hub_is_open());
    after(Action::HUB);
    CHECK(app.hub_is_open());
    after(Action::HUB);
    CHECK(!app.hub_is_open());
    done.insert(Action::HUB);
    CHECK(done.size() == static_cast<size_t>(Action::COUNT) - 1);  // all but NONE
}

// A box takes only the bodies of the groups that are shown
void test_hidden_groups(const fs::path& eight) {
    App app(eight, {}, SIZE);
    app.draw_frames();
    const auto boxed = [&app] {
        app.drag(RIGHT, {2, 2}, sf::Vector2i(SIZE) - sf::Vector2i(2, 2), 2);
        return app.state().selected;
    };
    CHECK(boxed().size() == 123);
    app.key("1");
    const std::vector<std::string> hidden = app.state().hidden_groups;
    CHECK(hidden.size() == 1);
    const Ids shown = boxed();
    CHECK(shown.size() == 63 && std::ranges::none_of(shown, [&hidden](const std::string& id) {
        return id.starts_with(hidden.at(0));
    }));
}

// A right click selects the heaviest body under it, and on nothing clears the selection; dragged,
// it selects the bodies in its box; hovering names the body under the cursor
void test_selecting(const fs::path& solar) {
    App app(solar, {}, SIZE);
    app.draw_frames();
    const ViewState state = app.state();
    const sf::Vector2i jupiter = pixel(window_position(state, "Jupiter"));
    const auto hovered = [&app] {
        app.draw_frames();
        return app.state().hovered;
    };
    CHECK(hovered().empty());
    app.move(jupiter);
    CHECK(hovered() == "Jupiter");
    // Out of the window, though XWayland may leave the cursor where it was last inside
    app.event(sf::Event::MouseLeft());
    CHECK(hovered().empty());
    app.event(sf::Event::MouseEntered());
    CHECK(hovered() == "Jupiter");
    app.press(LEFT, jupiter);  // nothing while the view is dragged
    CHECK(hovered().empty());
    app.release(LEFT, jupiter);
    CHECK(hovered() == "Jupiter");
    app.leave();
    CHECK(hovered().empty());
    app.press(RIGHT, jupiter);
    app.release(RIGHT, jupiter + sf::Vector2i(2, 0));  // a click still
    CHECK(app.state().selected == Ids{"Jupiter"});
    CHECK(last_message(app.state()) == "Selected Jupiter");
    app.draw_frames();

    const sf::Vector2i nothing = empty_place(state);
    app.press(RIGHT, nothing);
    app.release(RIGHT, nothing);
    CHECK(app.state().selected.empty());
    CHECK(last_message(app.state()) == "Cleared selection");

    // The inner planets' part of the window, either way round
    const sf::Vector2i a = CENTRE - sf::Vector2i(100, 60), b = CENTRE + sf::Vector2i(150, 80);
    Ids inside;
    for (const ViewState::SizedBody& body : state.sized_bodies) {
        if (sf::FloatRect(sf::Vector2f(a), sf::Vector2f(b - a)).contains(body.window_px)) {
            inside.push_back(body.id);
        }
    }
    CHECK(inside.size() > 5 && inside.size() < state.sized_bodies.size());
    app.drag(RIGHT, a, b, 3);
    CHECK(app.state().selected == inside);
    app.drag(RIGHT, b, a, 3);
    CHECK(app.state().selected == inside);
    // A press that grabs the view cancels a box
    app.press(RIGHT, a);
    app.move(b);
    app.draw_frames();
    app.press(LEFT, b);
    app.release(RIGHT, a);
    app.release(LEFT, b);
    CHECK(app.state().selected == inside);
}

// Going to the selection (C, Z) in half a second, unless something else moves the camera, and what
// it follows (Y) and tracks (T) from then on, until it is told otherwise
void test_following(const fs::path& solar) {
    App app(solar, {}, SIZE);
    app.set_steps_per_frame(200);
    app.draw_frames();
    const auto select = [&app](const std::string& id) {
        app.graphics().select_body(app.body(id));
        app.draw_frames();
    };
    const auto at = [&app](const std::string& id) {
        const ViewState state = app.state();
        return (state.view.target - position(app, id)).length() / state.view.distance_m;
    };
    // Nothing selected: nothing to go to, follow or track
    app.key("C");
    app.key("Y");
    app.key("T");
    CHECK(!app.state().going && app.state().followed.empty() && app.state().tracked.empty());

    select("Saturn");
    const double distance_m = app.state().view.distance_m;
    app.key("C");
    app.draw_frames(5);
    CHECK(app.state().going && at("Saturn") > 0.01);
    app.draw_frames(GO_TO_FRAMES);
    CHECK(!app.state().going && app.state().followed == Ids{"Saturn"});
    CHECK(at("Saturn") < 1e-12 && app.state().view.distance_m == distance_m);
    app.draw_frames(20);  // on it, as it goes
    CHECK(at("Saturn") < 1e-12);

    // Framed, its outline fills FRAME_FILL of the window's height
    app.key("Z");
    app.draw_frames(GO_TO_FRAMES);
    ViewState state = app.state();
    const auto saturn = std::ranges::find(state.sized_bodies, "Saturn", &ViewState::SizedBody::id);
    CHECK_NEAR(saturn->radius_px, FRAME_FILL * SIZE.y / 2.0, 1e-6 * SIZE.y);
    CHECK(saturn->look == Disc::Look::DISC && state.discs >= 1);

    // Any other move of the camera, and another selection, stop it on its way
    const std::vector<std::pair<std::string, std::function<void()>>> stops = {
            {"selection", [&] { app.graphics().select_body(app.body("Mars")); }},
            {"wheel", [&] { app.wheel(1, CENTRE); }},
            {"drag", [&] { app.drag(LEFT, CENTRE, CENTRE + sf::Vector2i(20, 0), 1); }},
            {"P", [&] { app.key("P"); }}, {"U", [&] { app.key("U"); }},
            {"Backspace", [&] { app.key("Backspace"); }}, {"flight", [&] {
                 app.key("Tab");
                 app.key_down("W");
             }}};
    for (const auto& [name, stop] : stops) {
        select("Jupiter");
        app.key("C");
        app.draw_frames(5);
        CHECK(app.state().going);
        stop();
        app.draw_frames();
        CHECK(!app.state().going);
        if (app.state().going) {
            fmt::println("  still going after: {}", name);
        }
    }
    app.key_up("W");
    app.key("Tab");
    app.key("Backspace");

    // Followed whatever is selected since, tracked too; with other bodies selected, those instead;
    // again with them selected, or with nothing, no longer
    select("Earth");
    app.key("Y");
    select("Moon");
    app.key("T");
    app.draw_frames(GO_TO_FRAMES);
    state = app.state();
    CHECK(state.followed == Ids{"Earth"} && state.tracked == Ids{"Moon"});
    // The Moon is at the window's centre, and the target on it
    CHECK((window_position(state, "Moon") - sf::Vector2f(CENTRE)).length() < 0.01f);
    CHECK(at("Moon") < 1e-9);
    app.key("Y");
    CHECK(app.state().followed == Ids{"Moon"});
    app.key("Y");
    CHECK(app.state().followed.empty());
    app.key("T");
    CHECK(app.state().tracked.empty());
    // Following alone keeps the camera where it is from the body
    select("Earth");
    app.key("Backspace");
    app.key("Y");
    const Vec earth = position(app, "Earth");
    const Vec offset = app.state().view.target - earth;
    app.draw_frames(20);
    const Vec moved = position(app, "Earth") - earth;
    CHECK(moved.length() > 1e8);
    CHECK((app.state().view.target - position(app, "Earth") - offset).length()
            < 1e-9 * moved.length());
    const sf::Vector2i nothing = empty_place(app.state());
    app.press(RIGHT, nothing);
    app.release(RIGHT, nothing);
    app.key("Y");
    CHECK(app.state().followed.empty());

    // Looking around in flight takes the view off what it tracks, and so does going elsewhere
    select("Mars");
    app.key("T");
    app.key("Tab");
    app.drag(LEFT, CENTRE, CENTRE + sf::Vector2i(30, 0), 2);
    CHECK(app.state().tracked.empty());
    app.key("Tab");
    app.key("T");
    select("Jupiter");
    app.key("Z");
    CHECK(app.state().tracked.empty() && app.state().followed == Ids{"Jupiter"});
    app.key("T");
    app.key("Backspace");
    CHECK(app.state().tracked.empty() && app.state().followed.empty());
}

// Drags turn, pan and look around by the cursor's motion, to the pixel, and the wheel zooms onto
// what is under it; each starts the trails anew
void test_camera(const fs::path& eight) {
    App app(eight, {}, SIZE);
    app.draw_frames();
    const sf::Vector2i motion(60, 25);
    const auto dragged = [&](sf::Mouse::Button button) {
        const Camera::View before = app.state().view;
        const uint64_t resets = app.state().trail_resets;
        app.drag(button, CENTRE, CENTRE + motion, 6);
        app.draw_frames(REST_FRAMES);
        CHECK(app.state().trail_resets > resets + 6);
        return std::pair(before, app.state().view);
    };
    const auto turned = [&](const Camera::View& a, const Camera::View& b) {
        return std::abs(b.yaw_rad - a.yaw_rad + CAMERA_TURN_RAD_PER_PX * motion.x) < 1e-9
               && std::abs(b.pitch_rad - a.pitch_rad - CAMERA_TURN_RAD_PER_PX * motion.y) < 1e-9
               && b.distance_m == a.distance_m;
    };
    // By as many pixels at the target's depth, along the window's axes
    const auto panned = [&](const Camera::View& a, const Camera::View& b) {
        const double px = a.distance_m / (SIZE.y / 2.0 / std::tan(a.fov_rad / 2.0));
        return std::abs((b.target - a.target).length() / px - sf::Vector2f(motion).length()) < 1e-6
               && b.yaw_rad == a.yaw_rad && b.pitch_rad == a.pitch_rad;
    };
    const auto [a, b] = dragged(LEFT);
    CHECK(turned(a, b) && b.target == a.target);
    const auto [c, d] = dragged(MIDDLE);
    CHECK(panned(c, d));
    app.key_down("Shift");
    const auto [e, f] = dragged(LEFT);
    app.key_up("Shift");
    CHECK(panned(e, f));
    // In flight, about the eye
    app.key("Tab");
    const auto [g, h] = dragged(LEFT);
    CHECK(turned(g, h) && (eye(h) - eye(g)).length() < 1e-9 * g.distance_m);

    // Its wheel sets the speed, the camera's distance, with the eye in place
    app.wheel(3, CENTRE);
    Camera::View now = app.state().view;
    CHECK_NEAR(now.distance_m / h.distance_m, std::pow(FLIGHT_SPEED_STEP, 3), 1e-9);
    CHECK((eye(now) - eye(h)).length() < 1e-9 * h.distance_m);
    app.key("Tab");
    app.key("Backspace");

    // While one button drags, the other changes nothing, and a right press ends it
    app.press(LEFT, CENTRE);
    app.press(MIDDLE, CENTRE);
    app.release(MIDDLE, CENTRE);
    app.move(CENTRE + motion);
    app.draw_frames(REST_FRAMES);
    CHECK(turned(a, app.state().view));
    app.press(RIGHT, CENTRE + motion);
    now = app.state().view;
    app.move(CENTRE);
    app.draw_frames(REST_FRAMES);
    CHECK(app.state().view == now);
    app.release(RIGHT, CENTRE + motion);
    // Also what the view hasn't taken in of it yet
    app.press(LEFT, CENTRE);
    app.move(CENTRE + motion);
    app.draw_frames();
    app.press(RIGHT, CENTRE + motion);
    now = app.state().view;
    app.draw_frames(REST_FRAMES);
    CHECK(app.state().view == now);
    app.release(RIGHT, CENTRE + motion);

    // Zoomed onto a star, which stays where it is on screen, and back
    app.key("Backspace");
    app.draw_frames();
    const sf::Vector2f star = window_position(app.state(), "alpha");
    const double distance_m = app.state().view.distance_m;
    for (const int steps : {5, -5}) {
        app.wheel(steps, pixel(star));
        app.draw_frames();
        CHECK((window_position(app.state(), "alpha") - star).length() < 1.5f);
    }
    CHECK_NEAR(app.state().view.distance_m / distance_m, 1.0, 1e-12);
    app.wheel(5, pixel(star));
    CHECK_NEAR(app.state().view.distance_m / distance_m, std::pow(ZOOM_FACTOR, -5), 1e-12);
}

// The flight's keys move the camera from their press to their release, or until the window loses
// the focus, and in flight alone
void test_flight(const fs::path& eight) {
    App app(eight, {}, SIZE);
    app.draw_frames();
    const auto moved = [&](uint32_t frames) {
        const Vec before = eye(app.state().view);
        app.draw_frames(frames);
        return (eye(app.state().view) - before).length() / app.state().view.distance_m;
    };
    app.key_down("W");
    CHECK(moved(10) == 0.0 && contains(last_message(app.state()), "Tab"));
    app.key_up("W");
    app.key("Tab");
    CHECK(app.state().flying);
    app.key_down("Tab");  // held: the key repeats
    app.key_down("Tab");
    app.key_up("Tab");
    CHECK(!app.state().flying);
    app.key("Tab");

    app.key_down("W");
    app.draw_frames(60);  // eased in
    CHECK_NEAR(moved(60), FLIGHT_SPEED, 1e-3);
    app.key_down("Shift");
    app.draw_frames(60);
    CHECK_NEAR(moved(60), FLIGHT_FAST_FACTOR * FLIGHT_SPEED, 1e-2);
    app.key_up("Shift");
    app.key_up("W");
    app.draw_frames(120);
    CHECK(moved(10) == 0.0);

    for (const char* key : {"R", "D"}) {
        app.key_down(key);
        app.draw_frames(10);
        app.event(sf::Event::FocusLost());
        app.draw_frames(120);
        CHECK(moved(10) == 0.0);
        app.event(sf::Event::FocusGained());
        app.key_up(key);
    }
    CHECK(app.state().view.roll_rad > 0.1);
    app.key_down("R");  // both level it
    app.key_down("F");
    app.draw_frames(180);
    CHECK(app.state().view.roll_rad == 0.0);
}

// Space stops the simulation and the trails where they are: the same picture for as long as it is
// paused, but for the dither, and the run goes on from there
void test_pause(const fs::path& eight) {
    App app(eight, {}, SIZE);
    app.set_steps_per_frame(5);
    for (const char* panel : {"F3", "F4"}) {  // the stats, and the messages, which fade
        app.key(panel);
    }
    app.draw_frames(60);
    app.key("Space");
    app.draw_frames(60);  // the exposure settles
    const uint64_t iteration = app.iteration();
    const sf::Image paused = app.image();
    app.draw_frames(60);
    CHECK(app.state().paused && app.iteration() == iteration);
    CHECK(difference(paused, app.image()) <= 2);
    // Measured, it stays paused too, and running, it stops wherever it is at the end
    CHECK(app.measure(0.02).steps_per_s == 0.0 && app.iteration() == iteration);
    app.key("Space");
    app.draw_frames(2);
    CHECK(!app.state().paused && app.iteration() == iteration + 10);
    CHECK(difference(paused, app.image()) > 50);
    const App::Speed speed = app.measure(0.05);
    CHECK(speed.frames > 1 && speed.steps_per_s > 100.0 && speed.gpu_frame_ms > 0.0);
    const uint64_t measured = app.iteration();
    app.draw_frames(2);
    CHECK(measured > iteration + 10 && app.iteration() == measured + 10);
}

// The scenario's card shows over it for a while of the frames' time, then fades out, unless a key
// or a button is pressed
void test_intro_card(const fs::path& eight) {
    constexpr double FPS = 10.0;
    using Seconds = std::chrono::duration<double>;
    constexpr double SHOWN_S = Seconds(Constants::Ui::INTRO_CARD_TIME).count(),
                     FADE_S = Seconds(Constants::Ui::INTRO_CARD_FADE_TIME).count();
    // How much the card shows `time_s` after the start
    const auto card = [&eight](double time_s) {
        const auto image = [&](bool dismissed) {
            App app(eight, {}, SIZE, FPS);
            if (dismissed) {
                app.key("Shift");
            }
            app.draw_frames(static_cast<uint32_t>(std::lround(time_s * FPS)) + 1);
            return app.image();
        };
        return difference(image(false), image(true));
    };
    const int shown = card(0.5);
    CHECK(shown > 50 && card(SHOWN_S) == shown);
    const int fading = card(SHOWN_S + 0.5 * FADE_S);
    CHECK(fading > 0 && fading < 0.8 * shown);
    CHECK(card(SHOWN_S + FADE_S + 1.0 / FPS) == 0);
}

// The finder and the hub open, take the keys, and close
void test_windows(const Scenarios& scenarios) {
    App app(scenarios.solar, {}, SIZE);
    app.draw_frames(2);
    const auto type = [&app](std::string_view text) {
        app.type(text);
        app.draw_frames(static_cast<uint32_t>(text.size()) + 2);  // a letter a frame
    };
    app.key("Enter");
    app.draw_frames(20);
    CHECK(app.state().finding);
    const sf::Image finder = app.image();
    app.draw_frames(58);  // its text cursor has blinked by now, in the frames' time
    CHECK(difference(finder, app.image()) > 50);
    type("jug");  // no toggles of J or G
    CHECK(app.state().selection_center_of_mass && !app.state().grid);
    app.key("Esc");
    app.draw_frames(3);  // sooner, Dear ImGui brings the text back
    CHECK(!app.state().finding && !app.hub_is_open());
    app.key("Enter");
    app.draw_frames(2);
    type("titania");
    app.key("Enter");
    app.draw_frames(2);
    CHECK(!app.state().finding && app.state().selected == Ids{"Titania"});
    app.key("Enter");
    app.draw_frames(2);
    app.press(LEFT, {20, 500});  // beside it
    app.release(LEFT, {20, 500});
    CHECK(!app.state().finding);

    app.key("Esc");
    app.draw_frames(2);
    CHECK(app.hub_is_open());
    const Camera::View view = app.state().view;
    app.move(CENTRE);
    app.draw_frames(2);
    app.wheel(3, CENTRE);  // the hub's
    app.drag(LEFT, {300, 500}, {400, 450}, 3);
    type("g");
    app.draw_frames(REST_FRAMES);
    CHECK(app.state().view == view && !app.state().grid);
    app.key("Esc");
    app.draw_frames(2);
    CHECK(!app.hub_is_open());
    app.wheel(3, CENTRE);
    CHECK(app.state().view.distance_m < view.distance_m);

    // Another scenario, picked there: its session starts anew
    app.key("Esc");
    app.draw_frames(2);
    type("another");
    app.key("Enter");
    app.draw_frames(4);
    CHECK(!app.hub_is_open() && app.bodies().n == 123 && app.state().frame < 4);
    app.set_steps_per_frame(1);
    app.draw_frames(3);
    CHECK(app.iteration() == 3);
}

// A resized window shows what one of that size from the start does, but for the dither: the same
// view, its target at the centre
void test_resize(const fs::path& eight) {
    const auto start = [&eight](std::optional<App>& app, sf::Vector2u size) {
        app.emplace(eight, Config::RealismOverrides(), size);
        app->key("F3");  // the stats count the frames
        app->draw_frames(3);
    };
    for (const sf::Vector2u size : {sf::Vector2u(1280, 810), sf::Vector2u(480, 270)}) {
        std::optional<App> app;
        start(app, SIZE);
        const Camera::View view = app->state().view;
        const sf::Vector2f before = window_position(app->state(), "alpha") - sf::Vector2f(CENTRE);
        app->resize(size);
        app->draw_frames(70);  // the config panel says the size once a second
        const ViewState state = app->state();
        CHECK(state.window_px == sf::Vector2<double>(size) && state.view == view);
        const sf::Vector2f now = window_position(state, "alpha") - sf::Vector2f(size) / 2.f;
        const float scale = static_cast<float>(size.y) / static_cast<float>(SIZE.y);
        CHECK((now - scale * before).length() < 0.01f);
        const sf::Image resized = app->image();
        app.reset();  // Dear ImGui is one app's at a time
        start(app, size);
        CHECK(difference(resized, app->image()) <= 2);
    }
}

// Runs a script on `config`, and returns every frame it drew, as a hash of its pixels, and what it
// reported
std::pair<std::vector<size_t>, std::vector<json>> run(const fs::path& config,
        const std::string& script) {
    App app(config, {}, SIZE);
    std::vector<size_t> frames;
    app.on_frame = [&] {
        const sf::Image image = app.image();
        const auto* pixels = reinterpret_cast<const char*>(image.getPixelsPtr());
        frames.push_back(std::hash<std::string_view>()({pixels, size_t{4} * SIZE.x * SIZE.y}));
    };
    std::vector<json> reports;
    std::istringstream stream(script);
    Drive::run_script(app, stream, "script", ".",
            [&reports](const json& report) { reports.push_back(report); });
    return {std::move(frames), std::move(reports)};
}

// The same script twice draws the same frames, to the last bit, and reports the same
void test_repeating(const fs::path& solar, const fs::path& eight) {
    // Every part of a frame that goes by the time, but the stats panel's, the simulation's clock's
    const std::string script = R"(key F3
            steps 40
            frames 20                 # the intro card, then trails
            key N
            key G
            click right 480 270
            key Z
            frames 40
            drag left 480 270 560 300 8
            frames 5
            key V                     # Speed
            key V                     # Doppler
            frames 40
            key Tab
            down W
            frames 15
            up W
            key Tab
            move 500 280
            wheel 4 500 280
            frames 20
            camera target=0,0,0 distance=1e12 yaw=20 pitch=60 roll=5 fov=50
            frames 10
            state end)";
    for (const fs::path& config : {solar, eight}) {
        const auto [frames, reports] = run(config, script);
        const auto [again, reports_again] = run(config, script);
        CHECK(frames.size() == 158 && again.size() == frames.size());
        const auto [first, second] = std::ranges::mismatch(frames, again);
        CHECK(first == frames.end());
        if (first != frames.end()) {
            fmt::println("  the frames differ from frame {} on", first - frames.begin());
        }
        // Not one picture all along
        CHECK(std::set(frames.begin(), frames.end()).size() > frames.size() / 2);
        CHECK(reports.size() == 1 && reports == reports_again);
        const json& view = reports.at(0).at("view");
        CHECK(view.at("distance_m") == 1e12);
        CHECK_NEAR(view.at("pitch_deg").get<double>(), 60.0, 1e-9);
    }
}

// A script that fails says where
void test_script_errors(const fs::path& eight) {
    const auto error = [&eight](const std::string& script) -> std::string {
        try {
            run(eight, script);
        }
        catch (const std::runtime_error& e) {
            return e.what();
        }
        return "";
    };
    CHECK(error("# nothing\n\nframes 1 # one\n").empty());
    CHECK(error("frames 1\n\n  jump 3").starts_with("script:3: "));
    for (const auto& [line, why] : std::map<std::string, std::string>{{"jump 3", "no such command"},
                 {"frames", "takes <n>"}, {"frames 1 2", "takes <n>"}, {"frames -1", "`-1`"},
                 {"frames 1.5", "`1.5`"}, {"key Ctrl+Foo", "`Foo`"}, {"click up 1 1", "`up`"},
                 {"select nobody", "`nobody`"}, {"camera zoom=3", "`zoom`"},
                 {"camera pitch=91", "91"}, {"camera target=delta", "`delta`"},
                 {"timestep 0", "0 isn't"}, {"resize 0 100", "0x100"},
                 {"record exit 3\nframes 1\nrecord off", "recording"}}) {
        const std::string said = error(line);
        CHECK(contains(said, why));
        if (!contains(said, why)) {
            fmt::println("  `{}`: {}", line, said);
        }
    }
}
}  // namespace

// test-app <solar-system.json>. Skipped (77) without a display or float render targets.
int main(int argc, const char* argv[]) {
    Log::verbosity = Log::Verbosity::ERROR;
    if (argc != 2) {
        fmt::println("Usage: {} <solar-system.json>", argv[0]);
        return 2;
    }
    if (!std::getenv("DISPLAY")) {
        fmt::println("Skipped: no display (DISPLAY isn't set)");
        return 77;
    }
    try {
        const sf::Context context;
        const HdrRenderer renderer({16, 16});
    }
    catch (const std::runtime_error& e) {
        fmt::println("Skipped: {}", e.what());
        return 77;
    }
    const Scenarios scenarios(argv[1]);
    test_actions(scenarios.solar, "Jupiter");
    test_actions(scenarios.eight, "alpha");
    test_selecting(scenarios.solar);
    test_hidden_groups(scenarios.eight);
    test_following(scenarios.solar);
    test_camera(scenarios.eight);
    test_flight(scenarios.eight);
    test_pause(scenarios.eight);
    test_intro_card(scenarios.eight);
    test_windows(scenarios);
    test_resize(scenarios.eight);
    test_repeating(scenarios.solar, scenarios.eight);
    test_script_errors(scenarios.eight);
    return Check::result();
}
