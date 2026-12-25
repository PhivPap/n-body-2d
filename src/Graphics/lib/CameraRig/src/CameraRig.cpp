#include "CameraRig/CameraRig.hpp"

#include <numbers>

#include "Constants/Constants.hpp"
#include "Logger/Logger.hpp"


namespace {
// The config's starting view, in radians
Camera::View config_view(const Config::Graphics::Camera& cfg) {
    using ConfigProjection = Config::Graphics::Camera::Projection;
    constexpr double DEG = std::numbers::pi / 180.0;
    return {.kind = cfg.projection == ConfigProjection::PERSPECTIVE
                            ? Projection::Kind::PERSPECTIVE
                            : Projection::Kind::ORTHOGRAPHIC,
            .target = cfg.target_m, .distance_m = cfg.distance_m, .yaw_rad = DEG * cfg.yaw_deg,
            .pitch_rad = DEG * cfg.pitch_deg, .fov_rad = DEG * cfg.fov_deg};
}

// Whether an anchor is of the bodies selected now
bool is_selection(const std::optional<CameraRig::Anchor>& anchor,
        const CameraRig::Selection& selection) {
    return anchor && anchor->bodies == selection.bodies;
}
}  // namespace


std::string_view projection_name(Projection::Kind kind) {
    using ConfigProjection = Config::Graphics::Camera::Projection;
    return Config::Graphics::Camera::projection_to_string(kind == Projection::Kind::PERSPECTIVE
                    ? ConfigProjection::PERSPECTIVE
                    : ConfigProjection::ORTHOGRAPHIC);
}

CameraRig::CameraRig(const Config::Graphics& cfg, sf::Vector2<double> window_size,
        const Bodies& bodies, const std::vector<Vec>& positions, ActionLog& log)
        : bodies(bodies), positions(positions), log(log),
          camera_(config_view(cfg.camera), window_size), trails_frame_(cfg.trails_frame) {}

Orbit::Target CameraRig::target(const std::vector<uint32_t>& indices) const {
    return Orbit::barycentre(indices, bodies.mass_data(), positions.data(), bodies.vel_data());
}

bool CameraRig::in_space() const {
    return trails_frame_ == TrailsFrame::WORLD;
}

// Following: the camera moves by as much as the followed bodies' centre of mass did since the last
// frame. Its moves add up exactly (Camera::move_target()), so that it keeps its offset from the
// centre of mass. With the trails fixed in space, they start anew every frame the camera moves,
// and the world trails show the tracked bodies' paths through space; in the followed bodies'
// frame, the trails move with them (the phosphor's stay on screen) and show motion relative to
// them. A go-to places the camera relative to the selection's centre of mass itself, every frame.
// Tracking: the camera then turns about its eye onto the tracked bodies' centre of mass (Track):
// its target goes onto it too, but in flight, where its distance is the speed. A go-to is to the
// tracked bodies themselves (go_to_selection()), which it brings the target onto.
CameraRig::Change CameraRig::advance(const Frame& frame, const Selection& selection) {
    Change change;
    if (drag_view(frame)) {
        change.trails_resets++;
    }
    // In flight, the camera moves by the frame's flight: like any other move, it stops a go-to
    if (flying && flight.advance(camera_, frame.time_s)) {
        go_to.reset();
        change.trails_resets++;
    }
    if (selection.bodies.empty()) {
        go_to.reset();
    }
    if (followed_) {
        const Orbit::Target now = target(followed_->bodies);
        const Vec moved = now.pos - followed_->at.pos;
        followed_->at = now;
        if (!in_space()) {
            change.trails_shift = moved;
        }
        if (!go_to) {
            const Camera before = camera_;
            camera_.move_target(moved);
            // In space, the trails on screen are wrong once the camera has moved, but for a move
            // too small to show in them
            if (in_space() && !follow_steady.holds(camera_.shift_px(before), frame.trails_fade_s,
                                      frame.time_s)) {
                change.trails_resets++;
            }
        }
    }
    const bool going = go_to.has_value();
    if (going) {
        if (!go_to->advance(camera_, selection.centre_of_mass, frame.time_s)) {
            go_to.reset();
        }
        change.trails_resets++;
    }
    if (tracked_) {
        tracked_->at = target(tracked_->bodies);
        if (going) {
            // The go-to places the camera this frame: the tracking takes over from the view
            // it leaves, not from where the camera looked when the tracking started
            track.emplace(camera_);
        }
        else {
            const Camera before = camera_;
            track->advance(camera_, tracked_->at.pos, frame.time_s, !flying);
            // The trails on screen are wrong once the view has turned, but for a turn too small
            // to show in them: onto bodies that barely move
            if (!track_steady.holds(camera_.shift_px(before), frame.trails_fade_s,
                        frame.time_s)) {
                change.trails_resets++;
            }
        }
    }
    return change;
}

// While the view is grabbed, the cursor's motion since the last frame turns the camera, pans it or
// looks around: taken in gradually (Drag), so that the view moves smoothly, and comes to rest
// shortly after the release. Whether it moved the camera.
bool CameraRig::drag_view(const Frame& frame) {
    if (grabbed_at) {
        drag.add(sf::Vector2<double>(frame.cursor - *grabbed_at));
        grabbed_at = frame.cursor;
    }
    const sf::Vector2<double> step = drag.take(frame.time_s);
    if (step == sf::Vector2<double>()) {
        return false;
    }
    if (view_drag == ViewDrag::TURN) {
        camera_.orbit(step);
    }
    else if (view_drag == ViewDrag::PAN) {
        camera_.pan(step);
    }
    else {
        camera_.look(step);
    }
    return true;
}

// Looking around in flight takes the view off what it tracked
CameraRig::Change CameraRig::grab(ViewDrag kind, sf::Vector2i cursor) {
    go_to.reset();
    if (kind != view_drag) {
        drag.clear();  // what is left of the last one would go on as this kind
    }
    view_drag = kind;
    grabbed_at = cursor;
    return {.panel = kind == ViewDrag::LOOK && stop_tracking("looking around")};
}

void CameraRig::release() {
    grabbed_at = std::nullopt;
}

void CameraRig::cancel_drag() {
    if (grabbed_at) {
        release();
        drag.clear();  // what it still holds would go on moving the view
    }
}

std::optional<CameraRig::ViewDrag> CameraRig::grabbed() const {
    return grabbed_at ? std::optional(view_drag) : std::nullopt;
}

// In flight, the wheel sets the speed instead: the camera's distance, about its eye, so that the
// view stays, and with the distance the near plane, which slowing down brings in
CameraRig::Change CameraRig::zoom(double delta, sf::Vector2i position) {
    go_to.reset();
    if (flying) {
        using Constants::Graphics::FLIGHT_SPEED_STEP;
        if (delta != 0.0
                && !camera_.scale_distance(delta > 0.0 ? FLIGHT_SPEED_STEP
                                                       : 1.0 / FLIGHT_SPEED_STEP)) {
            Log::warning("Reached the {} flight speed", delta > 0.0 ? "highest" : "lowest");
        }
        return {.trails_resets = 1, .panel = true};
    }
    if (delta > 0.0 && !camera_.dolly(1.0, sf::Vector2<double>(position))) {
        Log::warning("Reached max zoom, cannot zoom in");
    }
    else if (delta < 0.0 && !camera_.dolly(-1.0, sf::Vector2<double>(position))) {
        Log::warning("Reached min zoom, cannot zoom out");
    }
    return {.trails_resets = 1};
}

// Perspective or orthographic, at the target's scale
CameraRig::Change CameraRig::toggle_projection() {
    using Kind = Projection::Kind;
    go_to.reset();
    camera_.set_projection(
            camera_.view().kind == Kind::PERSPECTIVE ? Kind::ORTHOGRAPHIC : Kind::PERSPECTIVE);
    log.log(fmt::format("Projection: {}", projection_name(camera_.view().kind)));
    return {.trails_resets = 1, .panel = true};
}

CameraRig::Change CameraRig::top_view() {
    go_to.reset();
    camera_.top_view();
    log.log("Top view");
    return {.trails_resets = 1};
}

CameraRig::Change CameraRig::reset() {
    const bool was_followed = followed_.has_value();
    go_to.reset();
    drag.clear();
    followed_.reset();
    tracked_.reset();
    track.reset();
    camera_.reset();
    log.log("View reset");
    // The followed bodies' frame is gone, with the trails that were in it
    return {.trails_cleared = was_followed && !in_space(), .trails_resets = 1, .panel = true};
}

// Given again as it is, for a camera that stands still in a script, it keeps the trails
CameraRig::Change CameraRig::set_view(const Camera::View& view) {
    if (view == camera_.view()) {
        return {};
    }
    go_to.reset();
    drag.clear();
    camera_.set_view(view);
    return {.trails_resets = 1, .panel = true};
}

// The target stays at the window's centre, and the field of view spans its height
void CameraRig::resize(sf::Vector2<double> window_size) {
    camera_.resize(window_size);
}

// What the camera follows from now on: the bodies selected now, whatever is selected later, or
// nothing, with them still selected or with no selection. In the followed bodies' frame the
// trails then move another way, or stop moving: they start anew.
CameraRig::Change CameraRig::toggle_follow(const Selection& selection) {
    if (!followed_ && selection.bodies.empty()) {
        log.log("Follow: nothing is selected");
        return {};
    }
    if (followed_ && (selection.bodies.empty() || is_selection(followed_, selection))) {
        followed_.reset();
        log.log("Follow: off");
    }
    else {
        followed_ = {.bodies = selection.bodies, .at = target(selection.bodies)};
        log.log(fmt::format("Following {}", name(followed_)));
    }
    return {.trails_cleared = !in_space(), .trails_resets = in_space() ? 0u : 1u, .panel = true};
}

// What the camera looks at from now on, likewise: the view turns onto it over GO_TO_TIME
CameraRig::Change CameraRig::toggle_track(const Selection& selection) {
    if (!tracked_ && selection.bodies.empty()) {
        log.log("Track: nothing is selected");
        return {};
    }
    if (tracked_ && (selection.bodies.empty() || is_selection(tracked_, selection))) {
        stop_tracking("");
    }
    else {
        tracked_ = {.bodies = selection.bodies, .at = target(selection.bodies)};
        track.emplace(camera_);
        log.log(fmt::format("Tracking {}", name(tracked_)));
    }
    return {.panel = true};
}

// The view no longer turns with what it tracked: `why`, if another input took it off. Whether it
// tracked anything.
bool CameraRig::stop_tracking(std::string_view why) {
    if (!tracked_) {
        return false;
    }
    tracked_.reset();
    track.reset();
    log.log(why.empty() ? "Track: off" : fmt::format("Track: off ({})", why));
    return true;
}

// While the camera follows bodies, the trails drawn in one frame are wrong in the other: they all
// start anew
CameraRig::Change CameraRig::toggle_trails_frame() {
    trails_frame_ = in_space() ? TrailsFrame::FOLLOWED : TrailsFrame::WORLD;
    log.log(fmt::format("Trails: {}", in_space() ? "fixed in space" : "with the followed bodies"));
    return {.trails_cleared = followed_.has_value(), .trails_resets = followed_ ? 1u : 0u};
}

// A go-to takes the camera to the selection for good: it follows the selection from now on, as Y
// would make it, and if it tracks other bodies, it stops, since the selection is what it is to
// look at. Only a camera that followed other bodies had followed the selection after a go-to: at a
// fast playback the selection left the view the moment the glide ended, and Y then followed it
// from the empty place it had left (the Earth at 142 days a second, 1.9 AU away within a second).
// What is left of a drag, or a flight's coasting, would stop it at once.
CameraRig::Change CameraRig::go_to_selection(const Selection& selection, double distance_m) {
    Change change{.panel = true};
    go_to.emplace(camera_, selection.centre_of_mass, distance_m);
    drag.clear();
    flight.stop();
    if (!is_selection(followed_, selection)) {
        followed_ = {.bodies = selection.bodies, .at = target(selection.bodies)};
        log.log(fmt::format("Following {}", name(followed_)));
        change.trails_cleared = !in_space();
    }
    if (!is_selection(tracked_, selection)) {
        stop_tracking("going to the selection");
    }
    return change;
}

CameraRig::Change CameraRig::centre_selection(const Selection& selection) {
    if (selection.bodies.empty()) {
        return {};
    }
    const Change change = go_to_selection(selection, camera_.view().distance_m);
    log.log("Centering on selection CoM");
    return change;
}

CameraRig::Change CameraRig::frame_selection(const Selection& selection, double radius_m) {
    if (selection.bodies.empty()) {
        return {};
    }
    const Change change = go_to_selection(selection,
            radius_m > 0.0 ? camera_.framing_distance(radius_m) : camera_.view().distance_m);
    log.log("Framing the selection");
    return change;
}

void CameraRig::selection_changed() {
    go_to.reset();
}

CameraRig::Change CameraRig::toggle_flight() {
    flying = !flying;
    flight.stop();  // no coasting from an earlier flight
    drag.clear();   // nor what is left of a drag, which would turn the other way round
    log.log(fmt::format("Flight mode: {}", flying ? "Enabled" : "Disabled"));
    return {.panel = true};
}

// The flight keys do nothing else: pressed outside flight, they say how to fly (once a press:
// a held key repeats)
CameraRig::Change CameraRig::set_flight_key(Flight::Key key, bool held) {
    if (held && !flying && key != Flight::Key::FAST && !flight.is_held(key)) {
        log.log("W A S D Q E R F fly in flight mode: Tab");
    }
    flight.set_key(key, held);
    return {.panel = key == Flight::Key::FAST};
}

CameraRig::Change CameraRig::release_flight_keys() {
    flight.release_keys();
    return {.panel = true};
}

bool CameraRig::is_flying() const {
    return flying;
}

const Camera& CameraRig::camera() const {
    return camera_;
}

bool CameraRig::is_going() const {
    return go_to.has_value();
}

CameraRig::TrailsFrame CameraRig::trails_frame() const {
    return trails_frame_;
}

const std::optional<CameraRig::Anchor>& CameraRig::followed() const {
    return followed_;
}

const std::optional<CameraRig::Anchor>& CameraRig::tracked() const {
    return tracked_;
}

std::string CameraRig::name(const std::optional<Anchor>& anchor) const {
    if (!anchor) {
        return "";
    }
    const std::string& heaviest = bodies.id(anchor->at.heaviest);
    return anchor->bodies.size() == 1
                   ? heaviest
                   : fmt::format("{} +{}", heaviest, anchor->bodies.size() - 1);
}

std::optional<double> CameraRig::flight_speed() const {
    return flying ? std::optional(flight.speed() * camera_.view().distance_m) : std::nullopt;
}
