#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include "CameraRig/CameraRig.hpp"
#include "Check.hpp"
#include "Constants/Constants.hpp"
#include "Logger/Logger.hpp"
#include "fmt/format.h"

using namespace Constants::Graphics;
using Vec = Projection::Vec;
using Kind = Projection::Kind;
using Key = Flight::Key;
using ViewDrag = CameraRig::ViewDrag;
using TrailsFrame = CameraRig::TrailsFrame;
using Change = CameraRig::Change;
using Indices = std::vector<uint32_t>;
using Said = std::vector<std::string>;


namespace {
constexpr double FRAME_S = 1.0 / 60.0, FADE_S = 0.4;
constexpr sf::Vector2<double> WINDOW(1600.0, 900.0);
constexpr sf::Vector2i CENTRE(800, 450), MOTION(60, 25);
constexpr int GO_TO_FRAMES = 31;  // GO_TO_TIME, and one more
constexpr int REST_FRAMES = 60;   // what is left of a drag, or a flight, is over
constexpr double DISTANCE_M = 4e12;
constexpr uint32_t JUPITER = 1, IO = 2, EUROPA = 3, SATURN = 4;

// A camera over a Sun, two planets and two of Jupiter's moons, which move on from frame to frame,
// with who is selected; what each call changed is given back, and kept
struct View {
    const std::vector<Vec> velocities = {{0.0, 12.0, 0.0}, {-3e3, 1.2e4, 200.0},
            {1.4e4, 1.2e4, 300.0}, {-3e3, -1.7e3, 100.0}, {-8e3, 5e3, -100.0}};
    Bodies bodies{{"Sun", "Jupiter", "Io", "Europa", "Saturn"}, {2e30, 1.9e27, 9e22, 5e22, 5.7e26},
            {{1e6, -2e6, 0.0}, {7.5e11, 1e11, -1e10}, {7.5e11, 1.0042e11, -1e10},
                    {7.5067e11, 1e11, -1e10}, {-5e11, -1.3e12, 4e10}},
            std::vector<Vec>(velocities)};
    std::vector<Vec> positions{bodies.pos_data(), bodies.pos_data() + bodies.n};
    ActionLog log;
    Indices selected;
    sf::Vector2i cursor = CENTRE;
    bool moving = true;  // the bodies
    CameraRig rig;
    Change change;       // the last call's

    explicit View(TrailsFrame trails_frame = TrailsFrame::WORLD, Kind kind = Kind::PERSPECTIVE)
            : rig(config(trails_frame, kind), WINDOW, bodies, positions, log) {}

    static Config::Graphics config(TrailsFrame trails_frame, Kind kind) {
        using CameraConfig = Config::Graphics::Camera;
        Config::Graphics cfg{};
        cfg.camera = {.projection_str = "",
                .projection = kind == Kind::PERSPECTIVE ? CameraConfig::Projection::PERSPECTIVE
                                                        : CameraConfig::Projection::ORTHOGRAPHIC,
                .target_m = {1e9, 2e9, 3e9}, .distance_m = DISTANCE_M, .yaw_deg = -60.0,
                .pitch_deg = 30.0, .fov_deg = 45.0};
        cfg.trails_frame = trails_frame;
        return cfg;
    }

    // The bodies a day further, unless they stand still, and the next frame
    const Change& frame() {
        for (uint64_t k = 0; moving && k < bodies.n; k++) {
            positions[k] = bodies.pos(k) += 86400.0 * velocities[k];
        }
        return change = rig.advance(
                       {.cursor = cursor, .time_s = FRAME_S, .trails_fade_s = FADE_S},
                       selection());
    }
    // How many of them had the trails start anew
    int frames(int count) {
        int resets = 0;
        for (int k = 0; k < count; k++) {
            resets += frame().trails_resets > 0;
        }
        return resets;
    }

    void select(Indices bodies) {
        selected = std::move(bodies);
        rig.selection_changed();
    }
    CameraRig::Selection selection() const {
        return {.bodies = selected,
                .centre_of_mass = selected.empty() ? Vec() : centre_of(selected)};
    }
    const Change& follow() { return change = rig.toggle_follow(selection()); }
    const Change& track() { return change = rig.toggle_track(selection()); }
    const Change& centre() { return change = rig.centre_selection(selection()); }
    const Change& frame_sphere(double radius_m) {
        return change = rig.frame_selection(selection(), radius_m);
    }
    const Change& toggle_trails_frame() { return change = rig.toggle_trails_frame(); }
    const Change& toggle_projection() { return change = rig.toggle_projection(); }
    const Change& top_view() { return change = rig.top_view(); }
    const Change& reset() { return change = rig.reset(); }
    const Change& set(const Camera::View& view) { return change = rig.set_view(view); }
    const Change& grab(ViewDrag kind) { return change = rig.grab(kind, cursor); }
    const Change& zoom(double delta, sf::Vector2i at) { return change = rig.zoom(delta, at); }
    const Change& toggle_flight() { return change = rig.toggle_flight(); }
    const Change& hold(Key key) { return change = rig.set_flight_key(key, true); }
    const Change& let_go(Key key) { return change = rig.set_flight_key(key, false); }
    const Change& let_go() { return change = rig.release_flight_keys(); }

    Camera::View now() const {
        return rig.camera().view();
    }
    Vec eye() const {
        return rig.camera().projection().eye_position();
    }
    Vec centre_of(const Indices& of) const {
        return Orbit::barycentre(of, bodies.mass_data(), positions.data(), bodies.vel_data()).pos;
    }
    // How far the camera's target is from the bodies' centre of mass [m]
    double off(const Indices& of) const {
        return rig.camera().target_offset(centre_of(of)).length();
    }
    // How far from the window's centre they show
    double off_centre_px(const Indices& of) const {
        const Vec at = rig.camera().projection().to_window(centre_of(of));
        return std::hypot(at.x - WINDOW.x / 2.0, at.y - WINDOW.y / 2.0);
    }
    Indices followed() const {
        return rig.followed() ? rig.followed()->bodies : Indices();
    }
    Indices tracked() const {
        return rig.tracked() ? rig.tracked()->bodies : Indices();
    }
    // What was said since the last call
    Said said() {
        Said texts;
        for (const ActionLog::Entry& entry : log.entries()) {
            texts.push_back(entry.text);
        }
        log = ActionLog();
        return texts;
    }
};

bool same(const Change& a, const Change& b) {
    return a.trails_shift == b.trails_shift && a.trails_cleared == b.trails_cleared
           && a.trails_resets == b.trails_resets && a.panel == b.panel;
}

const Change NOTHING{}, PANEL{.panel = true}, ANEW{.trails_resets = 1},
        ANEW_PANEL{.trails_resets = 1, .panel = true},
        CLEARED_PANEL{.trails_cleared = true, .trails_resets = 1, .panel = true};

// It starts at the config's view, which stands still
void test_start() {
    for (const Kind kind : {Kind::PERSPECTIVE, Kind::ORTHOGRAPHIC}) {
        View v(TrailsFrame::FOLLOWED, kind);
        const Camera::View start = v.now();
        CHECK(start.kind == kind && start.target == Vec(1e9, 2e9, 3e9));
        CHECK(start.distance_m == DISTANCE_M && v.rig.camera().window_size() == WINDOW);
        CHECK_NEAR(start.yaw_rad, -std::numbers::pi / 3.0, 1e-15);
        CHECK_NEAR(start.pitch_rad, std::numbers::pi / 6.0, 1e-15);
        CHECK_NEAR(start.fov_rad, std::numbers::pi / 4.0, 1e-15);
        CHECK(v.rig.trails_frame() == TrailsFrame::FOLLOWED);
        CHECK(!v.rig.is_flying() && !v.rig.is_going() && !v.rig.grabbed() && !v.rig.flight_speed());
        CHECK(same(v.frame(), NOTHING) && v.now() == start && v.said().empty());
    }
}

// Y and T take the bodies selected then, whatever is selected since: again with them selected, or
// with nothing, stops, and with others goes on with those
void test_whom() {
    struct Verb {
        const Change& (View::*toggle)();
        Indices (View::*whom)() const;
        const char *doing, *name;
    };
    View v;
    for (const Verb& verb : {Verb{&View::follow, &View::followed, "Following", "Follow"},
                 Verb{&View::track, &View::tracked, "Tracking", "Track"}}) {
        const auto toggle = [&]() -> const Change& { return (v.*verb.toggle)(); };
        const auto whom = [&] { return (v.*verb.whom)(); };
        const Said off = {fmt::format("{}: off", verb.name)};
        v.select({});
        CHECK(same(toggle(), NOTHING) && whom().empty());
        CHECK(v.said() == Said{fmt::format("{}: nothing is selected", verb.name)});
        v.select({JUPITER});
        CHECK(same(toggle(), PANEL) && whom() == Indices{JUPITER});
        CHECK(v.said() == Said{fmt::format("{} Jupiter", verb.doing)});
        v.select({SATURN});
        v.frames(2);
        CHECK(whom() == Indices{JUPITER});
        CHECK(same(toggle(), PANEL) && whom() == Indices{SATURN});
        CHECK(v.said() == Said{fmt::format("{} Saturn", verb.doing)});
        CHECK(same(toggle(), PANEL) && whom().empty() && v.said() == off);
        // The heaviest names them
        v.select({IO, JUPITER, EUROPA});
        CHECK(same(toggle(), PANEL) && whom() == v.selected);
        CHECK(v.said() == Said{fmt::format("{} Jupiter +2", verb.doing)});
        v.select({});
        CHECK(same(toggle(), PANEL) && whom().empty() && v.said() == off);
    }
    // One of each: ride with Jupiter, look at Saturn
    CHECK(v.rig.name(v.rig.followed()).empty());
    v.select({JUPITER});
    v.follow();
    v.select({SATURN});
    v.track();
    CHECK(v.followed() == Indices{JUPITER} && v.tracked() == Indices{SATURN});
    CHECK(v.rig.name(v.rig.followed()) == "Jupiter" && v.rig.name(v.rig.tracked()) == "Saturn");
}

// Following moves the camera as the followed bodies' centre of mass goes, whose offset it keeps
// exactly, and changes nothing else of the view
void test_following() {
    for (const Indices& of : {Indices{JUPITER}, Indices{IO, JUPITER, EUROPA}}) {
        View v;
        v.select(of);
        v.follow();
        v.select({SATURN});
        const Camera::View start = v.now();
        const Vec offset = v.rig.camera().target_offset(v.centre_of(of));
        v.frames(1000);
        CHECK(v.rig.followed()->at.pos == v.centre_of(of));
        CHECK((v.rig.camera().target_offset(v.centre_of(of)) - offset).length() <= 1e-3);
        const Camera::View now = v.now();
        CHECK((now.target - start.target).length() > 1e11);
        CHECK(now.distance_m == start.distance_m && now.yaw_rad == start.yaw_rad
                && now.pitch_rad == start.pitch_rad);
        CHECK_NEAR(v.rig.followed()->at.vel.y, 1.2e4, 1.0);  // which colours go by
    }
}

// The trails, while the camera follows: fixed in space, they start anew with every frame whose
// move shows in them; in the followed bodies' frame, they move as the camera does. In the other
// frame (K), or that of other bodies, they are wrong: forgotten, and started anew.
void test_trails_frame() {
    View v;
    v.select({JUPITER});
    CHECK(same(v.toggle_trails_frame(), NOTHING) && same(v.toggle_trails_frame(), NOTHING));
    CHECK(v.said() == (Said{"Trails: with the followed bodies", "Trails: fixed in space"}));
    CHECK(same(v.follow(), PANEL) && v.frames(5) == 5);
    v.moving = false;
    CHECK(same(v.frame(), NOTHING));
    v.moving = true;
    // From so far that the followed body goes less than a pixel in a trail's life
    Camera::View far = v.now();
    far.distance_m = 1e17;
    CHECK(same(v.set(far), ANEW_PANEL) && v.frames(5) == 0);
    CHECK(same(v.reset(), ANEW_PANEL));

    v.follow();
    CHECK(same(v.toggle_trails_frame(), {.trails_cleared = true, .trails_resets = 1}));
    CHECK(v.rig.trails_frame() == TrailsFrame::FOLLOWED);
    for (int k = 0; k < 3; k++) {
        const Vec before = v.positions[JUPITER], target = v.now().target;
        v.frame();
        const Vec moved = v.positions[JUPITER] - before;
        CHECK(same(v.change, {.trails_shift = moved}) && moved.length() > 1e8);
        CHECK((v.now().target - target - moved).length() <= 1e-3);
    }
    v.select({SATURN});
    CHECK(same(v.follow(), CLEARED_PANEL));  // it, and then nothing
    CHECK(same(v.follow(), CLEARED_PANEL) && v.followed().empty() && same(v.frame(), NOTHING));
    v.follow();
    CHECK(same(v.reset(), CLEARED_PANEL) && same(v.reset(), ANEW_PANEL));
}

// Tracking turns the camera about its eye onto the tracked bodies in GO_TO_TIME, its target too,
// then keeps them in the window's centre, starting the trails anew while that shows. In flight the
// distance, its speed, stays.
void test_tracking() {
    for (const bool flying : {false, true}) {
        View v;
        if (flying) {
            v.toggle_flight();
        }
        const Indices of = {IO, JUPITER, EUROPA};
        v.select(of);
        const Vec eye = v.eye();
        v.track();
        v.select({});
        const double off_px = v.off_centre_px(of);
        v.frames(10);
        CHECK(off_px > 50.0 && v.off_centre_px(of) < off_px && v.off_centre_px(of) > 5.0);
        CHECK(v.frames(GO_TO_FRAMES - 10) == GO_TO_FRAMES - 10);
        for (int k = 0; k < 20; k++) {
            CHECK(same(v.frame(), ANEW) && v.off_centre_px(of) < 1e-6);
        }
        CHECK((v.eye() - eye).length() < 1e-9 * DISTANCE_M);
        CHECK(flying ? v.now().distance_m == DISTANCE_M : v.off(of) < 1.0);
        v.moving = false;
        v.frames(2);
        CHECK(v.frames(3) == 0);  // it doesn't turn onto bodies that stand still
    }
}

// C and Z take the camera to the selection in GO_TO_TIME, as it moves, and it follows it from then
// on. Framed, a sphere spans FRAME_FILL of the window's height; without one, or centred, the
// distance stays.
void test_going() {
    for (const double radius_m : {-1.0, 0.0, 3e9}) {  // below 0: centred
        View v;
        const bool centred = radius_m < 0.0;
        const auto go = [&]() -> const Change& {
            return centred ? v.centre() : v.frame_sphere(radius_m);
        };
        CHECK(same(go(), NOTHING) && !v.rig.is_going() && v.said().empty());
        v.select({SATURN});
        CHECK(same(go(), PANEL) && v.rig.is_going() && v.followed() == Indices{SATURN});
        const char* message = centred ? "Centering on selection CoM" : "Framing the selection";
        CHECK(v.said() == (Said{"Following Saturn", message}));
        double off = v.off({SATURN});
        for (int k = 0; k < GO_TO_FRAMES - 1; k++) {
            CHECK(same(v.frame(), ANEW) && v.off({SATURN}) < off);
            off = v.off({SATURN});
        }
        v.frame();
        CHECK(!v.rig.is_going() && v.off({SATURN}) == 0.0);
        if (radius_m > 0.0) {
            const double q = FRAME_FILL * std::tan(v.now().fov_rad / 2.0);
            CHECK_NEAR(v.now().distance_m / radius_m, std::sqrt(1.0 + 1.0 / (q * q)), 1e-9);
        }
        else {
            CHECK(v.now().distance_m == DISTANCE_M);
        }
        v.frames(50);
        CHECK(v.off({SATURN}) < 1e-3);
        CHECK(same(go(), PANEL) && v.said() == Said{message});  // followed already
    }
}

// In the followed bodies' frame, a go-to to others leaves the trails of the frame it had, and the
// trails move with them on the way
void test_going_in_their_frame() {
    View v(TrailsFrame::FOLLOWED);
    const Change cleared{.trails_cleared = true, .panel = true};
    v.select({JUPITER});
    CHECK(same(v.centre(), cleared) && same(v.centre(), PANEL));
    const Vec before = v.positions[JUPITER];
    v.frame();
    CHECK(same(v.change, {.trails_shift = v.positions[JUPITER] - before, .trails_resets = 1}));
    v.select({SATURN});
    CHECK(same(v.centre(), cleared));
}

// Any other move of the camera stops a go-to where it is, and so does another selection, or none;
// what doesn't move the camera doesn't
void test_stopping() {
    struct Input {
        const char* name;
        bool stops;
        std::function<void(View&)> give;
    };
    const std::vector<Input> inputs = {{"nothing", false, [](View&) {}},
            {"others selected", true, [](View& v) { v.select({JUPITER}); }},
            {"nothing selected", true, [](View& v) { v.selected.clear(); }},
            {"a grab", true, [](View& v) { v.grab(ViewDrag::TURN); }},
            {"the wheel", true, [](View& v) { v.zoom(1.0, CENTRE); }},
            {"P", true, [](View& v) { v.toggle_projection(); }},
            {"U", true, [](View& v) { v.top_view(); }},
            {"Backspace", true, [](View& v) { v.reset(); }},
            {"a script's view", true, [](View& v) {
                 Camera::View view = v.now();
                 view.yaw_rad = 0.0;
                 v.set(view);
             }},
            {"flight", true, [](View& v) {
                 v.toggle_flight();
                 v.hold(Key::FORWARD);
             }},
            {"the same view", false, [](View& v) { v.set(v.now()); }},
            {"Tab", false, [](View& v) { v.toggle_flight(); }},
            {"a flight key out of flight", false, [](View& v) { v.hold(Key::FORWARD); }},
            {"Y", false, [](View& v) { v.follow(); }}, {"T", false, [](View& v) { v.track(); }},
            {"K", false, [](View& v) { v.toggle_trails_frame(); }}};
    for (const Input& input : inputs) {
        View v;
        v.select({SATURN});
        v.centre();
        v.frames(5);
        CHECK(v.rig.is_going());
        input.give(v);
        v.frame();
        CHECK(v.rig.is_going() == !input.stops);
        if (v.rig.is_going() == input.stops) {
            fmt::println("  {}", input.name);
        }
    }
}

// A go-to ends what is left of a drag and of a flight, either of which would stop it at once
void test_going_from_motion() {
    View v;
    v.select({SATURN});
    v.grab(ViewDrag::TURN);
    v.cursor += MOTION;
    v.frame();
    v.rig.release();
    v.centre();
    const double yaw_rad = v.now().yaw_rad;
    v.frames(GO_TO_FRAMES);
    CHECK(v.off({SATURN}) == 0.0 && v.now().yaw_rad == yaw_rad);

    v.toggle_flight();
    v.hold(Key::RIGHT);
    v.frames(20);
    v.let_go(Key::RIGHT);
    CHECK(v.off({SATURN}) > 0.01 * DISTANCE_M);
    v.centre();
    v.frames(GO_TO_FRAMES);
    CHECK(!v.rig.is_going() && v.off({SATURN}) == 0.0);
}

// A go-to to other bodies than the tracked ones ends the tracking. To those, the view turns onto
// them from where the go-to leaves it, not from where it looked when the tracking started.
void test_going_and_tracking() {
    View v;
    v.select({JUPITER});
    v.track();
    v.frames(GO_TO_FRAMES);
    v.select({SATURN});
    v.said();
    v.centre();
    CHECK(v.tracked().empty());
    CHECK(v.said()
            == (Said{"Following Saturn", "Track: off (going to the selection)",
                    "Centering on selection CoM"}));

    View w;
    w.moving = false;
    w.select({SATURN});
    w.track();
    w.frames(3);
    w.centre();
    CHECK(w.tracked() == Indices{SATURN});
    double off_px = w.off_centre_px({SATURN});
    for (int k = 0; k < 2 * GO_TO_FRAMES; k++) {  // nearer with every frame, and there it stays
        w.frame();
        CHECK(w.off_centre_px({SATURN}) <= off_px + 1e-6);
        off_px = w.off_centre_px({SATURN});
    }
    CHECK(off_px < 1e-6);
}

// A drag turns, pans or looks around by the cursor's motion, to the pixel, a part of it a frame,
// starting the trails anew, and what is left when it is released comes too
void test_dragging() {
    for (const ViewDrag kind : {ViewDrag::TURN, ViewDrag::PAN, ViewDrag::LOOK}) {
        View v;
        const Camera::View a = v.now();
        const Vec eye = v.eye();
        const auto way = [&] {
            return kind == ViewDrag::PAN ? (v.now().target - a.target).length()
                                         : std::abs(v.now().yaw_rad - a.yaw_rad);
        };
        CHECK(same(v.grab(kind), NOTHING) && v.rig.grabbed() == kind);
        CHECK(same(v.frame(), NOTHING));  // the cursor rests
        v.cursor += MOTION;
        CHECK(same(v.frame(), ANEW));
        const double first = way();
        v.rig.release();
        CHECK(!v.rig.grabbed());
        v.cursor += MOTION;  // no longer the view's
        CHECK(v.frames(REST_FRAMES) > 5 && same(v.frame(), NOTHING));
        CHECK(first > 0.0 && first < 0.9 * way());
        const Camera::View b = v.now();
        if (kind == ViewDrag::PAN) {
            const double px_m = a.distance_m / (WINDOW.y / 2.0 / std::tan(a.fov_rad / 2.0));
            CHECK_NEAR(way() / px_m, sf::Vector2<double>(MOTION).length(), 1e-6);
            CHECK(b.yaw_rad == a.yaw_rad && b.pitch_rad == a.pitch_rad);
        }
        else {
            CHECK_NEAR(b.yaw_rad - a.yaw_rad, -CAMERA_TURN_RAD_PER_PX * MOTION.x, 1e-12);
            CHECK_NEAR(b.pitch_rad - a.pitch_rad, CAMERA_TURN_RAD_PER_PX * MOTION.y, 1e-12);
            const Vec moved = kind == ViewDrag::TURN ? b.target - a.target : v.eye() - eye;
            CHECK(moved.length() < 1e-9 * a.distance_m);
        }
        CHECK(b.distance_m == a.distance_m && v.said().empty());
    }
}

// What is left of a drag doesn't go on as one of another kind, nor once it is cancelled, the view
// placed or flight switched
void test_drag_endings() {
    const std::vector<std::pair<const char*, std::function<void(View&)>>> endings = {
            {"another kind", [](View& v) { v.grab(ViewDrag::PAN); }},
            {"cancelled", [](View& v) { v.rig.cancel_drag(); }},
            {"Backspace", [](View& v) { v.reset(); }},
            {"a script's view", [](View& v) {
                 Camera::View view = v.now();
                 view.distance_m *= 2.0;
                 v.set(view);
             }},
            {"Tab", [](View& v) { v.toggle_flight(); }}};
    for (const auto& [name, end] : endings) {
        View v;
        v.grab(ViewDrag::TURN);
        v.cursor += MOTION;
        v.frame();
        end(v);
        const Camera::View view = v.now();
        const bool ended = v.frames(REST_FRAMES) == 0 && v.now() == view;
        CHECK(ended);
        if (!ended) {
            fmt::println("  {}", name);
        }
    }
    // One of the same kind takes it over, and cancelling a drag that was released leaves it
    View v;
    const double yaw_rad = v.now().yaw_rad;
    for (int k = 0; k < 2; k++) {
        v.grab(ViewDrag::TURN);
        v.cursor += MOTION;
        v.frame();
        v.rig.release();
    }
    v.rig.cancel_drag();
    v.frames(REST_FRAMES);
    CHECK_NEAR(v.now().yaw_rad - yaw_rad, -2.0 * CAMERA_TURN_RAD_PER_PX * MOTION.x, 1e-12);
}

// Looking around takes the view off what it tracks; turning and panning go round it
void test_looking_around() {
    for (const ViewDrag kind : {ViewDrag::TURN, ViewDrag::PAN, ViewDrag::LOOK}) {
        View v;
        const bool ends = kind == ViewDrag::LOOK;
        CHECK(same(v.grab(kind), NOTHING));  // nothing is tracked
        v.select({SATURN});
        v.track();
        v.said();
        CHECK(same(v.grab(kind), ends ? PANEL : NOTHING) && v.tracked().empty() == ends);
        CHECK(v.said() == (ends ? Said{"Track: off (looking around)"} : Said{}));
    }
}

// The wheel zooms onto what is under it, a step an event, and in flight sets the speed, the
// camera's distance, about its eye; at the end of the distance's range the camera stays
void test_wheel() {
    View v;
    const sf::Vector2i at(1200, 300);
    const auto under = [&] {  // the point at the target's depth there
        const Projection p = v.rig.camera().projection();
        const sf::Vector2<double> offset = sf::Vector2<double>(at) - p.axis_px;
        return v.now().target + (offset.x * p.right + offset.y * p.down) / p.reference_scale;
    };
    const Vec there = under();
    CHECK(same(v.zoom(1.0, at), ANEW));
    CHECK_NEAR(v.now().distance_m, DISTANCE_M / ZOOM_FACTOR, 1.0);
    CHECK((under() - there).length() < 1e-9 * DISTANCE_M);
    CHECK(same(v.zoom(-3.0, at), ANEW));
    CHECK_NEAR(v.now().distance_m, DISTANCE_M, 1.0);

    v.toggle_flight();
    CHECK(v.rig.flight_speed() == FLIGHT_SPEED * v.now().distance_m);
    const Vec eye = v.eye();
    for (const auto [delta, steps] : {std::pair(1.0, 1), {-1.0, 0}, {-1.0, -1}}) {
        CHECK(same(v.zoom(delta, at), ANEW_PANEL));
        CHECK_NEAR(v.now().distance_m, DISTANCE_M * std::pow(FLIGHT_SPEED_STEP, steps), 1.0);
    }
    CHECK((v.eye() - eye).length() < 1e-9 * DISTANCE_M);
    v.toggle_flight();

    for (const auto [end_m, beyond] : {std::pair(CAMERA_DISTANCE_RANGE.first, 1.0),
                 std::pair(CAMERA_DISTANCE_RANGE.second, -1.0)}) {
        Camera::View view = v.now();
        view.distance_m = end_m;
        v.set(view);
        CHECK(same(v.zoom(beyond, at), ANEW) && v.now() == view);
        CHECK(same(v.zoom(-beyond, at), ANEW) && v.now() != view);
    }
}

// P, U, Backspace and a script's view place the camera, which the keys say, and start the trails
// anew; Backspace also follows and tracks nothing
void test_placing() {
    View v;
    const Camera::View start = v.now();
    v.select({JUPITER});
    v.follow();
    v.track();
    v.frames(5);
    v.said();
    const Camera::View before = v.now();
    CHECK(same(v.toggle_projection(), ANEW_PANEL) && v.now().kind == Kind::ORTHOGRAPHIC);
    CHECK(v.now().target == before.target && v.now().distance_m == before.distance_m);
    CHECK(same(v.top_view(), ANEW) && v.now().pitch_rad == std::numbers::pi / 2.0);
    CHECK(v.now().yaw_rad == before.yaw_rad && v.followed() == Indices{JUPITER});
    CHECK(same(v.toggle_projection(), ANEW_PANEL) && v.now().kind == Kind::PERSPECTIVE);
    CHECK(same(v.reset(), ANEW_PANEL) && v.now() == start);
    CHECK(v.followed().empty() && v.tracked().empty() && same(v.frame(), NOTHING));
    CHECK(v.said()
            == (Said{"Projection: Orthographic", "Top view", "Projection: Perspective",
                    "View reset"}));

    const Camera::View any{.kind = Kind::ORTHOGRAPHIC, .target = {1.0, 2.0, 3.0},
            .distance_m = 5.0, .yaw_rad = 0.1, .pitch_rad = -0.2, .fov_rad = 0.5, .roll_rad = 0.3};
    CHECK(same(v.set(any), ANEW_PANEL) && v.now() == any);
    CHECK(same(v.set(any), NOTHING) && v.said().empty());
    v.rig.resize({640.0, 480.0});
    CHECK(v.now() == any && v.rig.camera().window_size() == sf::Vector2<double>(640.0, 480.0));
    v.reset();
    CHECK(v.now() == start);
}

// The flight keys move the camera while flight is on, and out of it say how to turn it on, once a
// press; it coasts when they are released, and stops at once when flight ends
void test_flight() {
    View v;
    const Said how = {"W A S D Q E R F fly in flight mode: Tab"};
    const Camera::View start = v.now();
    CHECK(same(v.hold(Key::FORWARD), NOTHING) && same(v.hold(Key::FORWARD), NOTHING));
    CHECK(v.said() == how && v.frames(5) == 0 && v.now() == start);  // held, a key repeats
    CHECK(same(v.hold(Key::FAST), PANEL) && same(v.let_go(Key::FAST), PANEL) && v.said().empty());
    CHECK(same(v.let_go(Key::FORWARD), NOTHING) && same(v.hold(Key::FORWARD), NOTHING));
    CHECK(v.said() == how);

    // Forward, along the view's axis: held since before
    CHECK(same(v.toggle_flight(), PANEL) && v.rig.is_flying());
    CHECK(v.said() == Said{"Flight mode: Enabled"});
    CHECK(v.frames(30) == 30 && v.said().empty());
    const Vec way = v.now().target - start.target;
    CHECK_NEAR(way.dot(v.rig.camera().projection().forward) / way.length(), 1.0, 1e-9);
    CHECK(v.rig.flight_speed() == FLIGHT_SPEED * DISTANCE_M);
    v.hold(Key::FAST);
    CHECK_NEAR(*v.rig.flight_speed(), FLIGHT_FAST_FACTOR * FLIGHT_SPEED * DISTANCE_M, 1.0);

    for (const bool ended : {false, true}) {
        v.hold(Key::FORWARD);
        v.frames(30);
        CHECK(same(v.let_go(), PANEL));
        if (ended) {
            CHECK(same(v.toggle_flight(), PANEL) && !v.rig.flight_speed());
            CHECK(v.said() == Said{"Flight mode: Disabled"});
            v.toggle_flight();
        }
        CHECK(same(v.frame(), ended ? NOTHING : ANEW));
        v.frames(120);
        CHECK(same(v.frame(), NOTHING));
    }
}
}  // namespace

int main() {
    Log::verbosity = Log::Verbosity::ERROR;
    test_start();
    test_whom();
    test_following();
    test_trails_frame();
    test_tracking();
    test_going();
    test_going_in_their_frame();
    test_stopping();
    test_going_from_motion();
    test_going_and_tracking();
    test_dragging();
    test_drag_endings();
    test_looking_around();
    test_wheel();
    test_placing();
    test_flight();
    return Check::result();
}
