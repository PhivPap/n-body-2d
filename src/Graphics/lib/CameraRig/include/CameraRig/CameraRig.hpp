#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ActionLog/ActionLog.hpp"
#include "Body/Body.hpp"
#include "Camera/Camera.hpp"
#include "Camera/Motion.hpp"
#include "Config/Config.hpp"
#include "Orbit/Orbit.hpp"


// A projection's name, as configs give it
std::string_view projection_name(Projection::Kind kind);

// The view's camera and all that moves it: drags of the view, the wheel, free flight, the keys
// that place it, and the bodies it goes to, follows and tracks. It draws nothing: each call returns
// what it changed for the trails on screen and the config panel, which its caller sees to, and what
// there is to say goes to the log.
class CameraRig {
public:
    using Vec = Projection::Vec;
    using TrailsFrame = Config::Graphics::TrailsFrame;

    // What dragging the grabbed view does to the camera: turn it around its target, pan it, or
    // turn it around its eye (looking around, in flight)
    enum class ViewDrag { TURN, PAN, LOOK };

    // The bodies selected now, maybe none, and their centre of mass
    struct Selection {
        const std::vector<uint32_t>& bodies;
        Vec centre_of_mass;
    };

    // What the camera follows (it moves with them) or tracks (it looks at them): the bodies that
    // were selected when that was set, whatever is selected since, and their centre of mass as of
    // the last frame
    struct Anchor {
        std::vector<uint32_t> bodies;
        Orbit::Target at;
    };

    // The time and the cursor of a frame
    struct Frame {
        sf::Vector2i cursor;
        double time_s;         // since the last frame
        double trails_fade_s;  // how long the trails take to fade
    };

    // What a call changed
    struct [[nodiscard]] Change {
        // The world trails move by as much as the followed bodies did, whose frame they are in
        Vec trails_shift{};
        // The world trails are forgotten: they were drawn in another frame
        bool trails_cleared = false;
        // How many moves of the camera the trails on screen don't hold for: they start anew
        uint32_t trails_resets = 0;
        // What the config panel says of the camera
        bool panel = false;
    };

    // `positions`: the frame's copy of the bodies' positions, which the followed, tracked and
    // selected ones are taken from; their velocities are read live. `log`: what there is to say.
    CameraRig(const Config::Graphics& cfg, sf::Vector2<double> window_size, const Bodies& bodies,
            const std::vector<Vec>& positions, ActionLog& log);

    // The frame's motions, once the positions are the frame's: a drag's, flight's, and those of the
    // bodies that the camera follows, goes to (the selection) and tracks
    Change advance(const Frame& frame, const Selection& selection);

    // The grabbed view follows the cursor until it is released. Taken in gradually (Drag), the
    // drag goes on for a moment then, unless it is cancelled instead.
    Change grab(ViewDrag kind, sf::Vector2i cursor);
    void release();
    void cancel_drag();
    std::optional<ViewDrag> grabbed() const;  // what the drag does, while there is one
    // A wheel step dollies towards the point under `position` at the target's depth; in flight it
    // sets the speed
    Change zoom(double delta, sf::Vector2i position);

    Change toggle_projection();
    Change top_view();
    Change reset();  // to the config's view, which follows and tracks nothing
    // Any view, exactly, as a script gives it; the one it is changes nothing
    Change set_view(const Camera::View& view);
    void resize(sf::Vector2<double> window_size);

    // The camera moves with the bodies selected now (their centre of mass), or looks at them,
    // from now on, whatever is selected later; with them still selected, or nothing, it stops
    Change toggle_follow(const Selection& selection);
    Change toggle_track(const Selection& selection);
    // Trails fixed in space, or moving with the followed bodies
    Change toggle_trails_frame();
    // Both go to the selection's centre of mass over GO_TO_TIME, unless something else moves the
    // camera meanwhile, and follow it from then on. Framing it also goes to the distance that shows
    // a sphere of `radius_m` around it (Camera::framing_distance()), unless that is 0.
    Change centre_selection(const Selection& selection);
    Change frame_selection(const Selection& selection, double radius_m);
    void selection_changed();  // it no longer goes to the old one

    // Free flight: the flight keys move and roll the camera while it is on (Flight); pressed
    // while it is off, they say how to turn it on
    Change toggle_flight();
    Change set_flight_key(Flight::Key key, bool held);
    Change release_flight_keys();
    bool is_flying() const;

    const Camera& camera() const;
    bool is_going() const;  // to the selection
    TrailsFrame trails_frame() const;
    const std::optional<Anchor>& followed() const;
    const std::optional<Anchor>& tracked() const;
    // For the config panel: an anchor's heaviest body's id, and how many more bodies it has
    // ("Jupiter +4"), "" for none, and what the flight keys move the camera at [m/s], in flight
    std::string name(const std::optional<Anchor>& anchor) const;
    std::optional<double> flight_speed() const;

private:
    const Bodies& bodies;
    const std::vector<Vec>& positions;
    ActionLog& log;
    Camera camera_;
    bool flying = false;
    Flight flight;
    Drag drag;  // the grabbed view's, taken in gradually
    std::optional<sf::Vector2i> grabbed_at{};
    ViewDrag view_drag = ViewDrag::TURN;  // while the view is grabbed
    // To the selection, while it goes: any other camera input stops it where it is
    std::optional<GoTo> go_to{};
    std::optional<Anchor> followed_{}, tracked_{};
    std::optional<Track> track{};  // the view's turn onto the tracked bodies, while there are any
    // Whether following, and turning onto the tracked bodies, leave the trails on screen
    Steady follow_steady, track_steady;
    TrailsFrame trails_frame_;

    Orbit::Target target(const std::vector<uint32_t>& indices) const;
    bool in_space() const;  // the trails
    bool drag_view(const Frame& frame);
    bool stop_tracking(std::string_view why);
    Change go_to_selection(const Selection& selection, double distance_m);
};
