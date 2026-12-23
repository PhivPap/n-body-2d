#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Camera/Projection.hpp"
#include "Config/Config.hpp"
#include "Render/Cue.hpp"
#include "Render/Disc.hpp"
#include "SFML/Graphics/VertexArray.hpp"
#include "SFML/System/Vector3.hpp"


// Trails kept in the world rather than on screen: those of the tracked bodies (the ones with a
// radius, the named ones and a small selection, or a small universe's), so that they survive the
// camera's moves. A body with a radius has no other: its trail is drawn anew every frame, up to
// where it is now, everywhere as wide as the body was there (Disc::trail_radius_px()), so that it
// is the same whether the camera moves or not, and takes a new size of the splats all along at
// once. It shows at full brightness, fading with its age, whatever its body's light: Jupiter gives
// 25,000 times the light of Ceres, and in a shadow a body gives none. The bigger bodies' trails lie
// over the smaller ones', and a body too close on screen to the bigger one it goes round to be told
// apart from it has none, unless it's selected (TRAIL_APART_PX). The trails of the others the
// renderer's phosphor keeps on screen until the camera moves (restart()): these stand in for what
// it lost of them, up to that frame, and the phosphor draws them on from there. So no trail shows
// twice, and once the camera has been still for the fade time, the phosphor draws them all again.
// Each trail keeps its body's positions, its velocities relative to the reference frame then and
// whether it was highlighted, in a ring of its own, for the fade time: sampled at least
// WORLD_TRAIL_SAMPLE_INTERVAL of trail time apart (real time, which stands still while paused), all
// at once (a tick), while the newest samples of the trails drawn up to a frame between ticks move
// up to it. The rings hold WORLD_TRAIL_SAMPLES_MAX samples in all, further apart where more would
// be needed. A body no longer tracked keeps its trail until it fades. The lines that stand in for
// the phosphor's are kept as long as their view holds, only older.
//
// While the view follows the selection with the trails in its frame, they move with it (shift()),
// as the phosphor's stay on screen: they show motion relative to the followed selection. Without
// shifts, they are as precise as the positions.
class WorldTrails {
public:
    // What a frame samples: every body's position, and the tracked bodies' velocities at least
    struct Frame {
        const sf::Vector3<double>* positions;
        const sf::Vector3<double>* velocities;
        sf::Vector3<double> reference;  // the velocity frame (Speed and Doppler)
        double frame_time_s;            // trail time since the last frame: 0 while paused
        double fade_s;                  // 0 (no trails) forgets every trail
        std::span<const Cue::SizedBody> sized{};  // by index, the same every frame
    };

    // The bodies to track from now on: indices into the vertices, without duplicates
    void track(std::vector<uint32_t> bodies);
    // The phosphor starts anew with the next frame: the trails that stand in for its show up to it
    void restart();
    // Moves every trail by `delta`, as the view moves while following the selection
    void shift(sf::Vector3<double> delta);
    // Forgets every trail and every shift: the tracked bodies start anew
    void clear();
    // Samples the tracked bodies if due or if one starts or stops being tracked, else moves the
    // newest samples of those with a radius up to now, and the others' if the phosphor starts
    // anew, and drops what faded. `vertices`: the bodies' highlights.
    void update(const sf::VertexArray& vertices, const Frame& frame);
    // The frame's trail segments through the projection of `discs` (see segments()), cut at its
    // near plane and clipped to the window grown by `margin_px`, with the depth codes of `depth`.
    // `vertices`: the bodies' groups, and the light of those without a radius.
    void build(const sf::VertexArray& vertices, const Disc::View& discs,
            sf::Vector2f window_size, float margin_px, Config::Graphics::ColorMode color_mode,
            const Cue::Depth& depth);
    // Lines from where a body was to where it was next: those that stand in for the phosphor's
    // trails, up to its last start, newest first, then those of the bodies with a radius, up to
    // now, of which each lies over the ones after it: the selection's first, then the biggest
    // bodies', and of bodies alike the newest first. Both ends have the latter's render group and
    // highlight (BodyVertex), and each its depth code (the shaders' cue takes the newer end's). In
    // their texture coordinates, the newer end has its speed (Speed: x) or its velocity along the
    // line of sight (Doppler: y), and the line's age (seconds, its own: y, or x in Doppler); the
    // older end half the line's width (pixels: x) and its light on a pixel (y), over that of the
    // splat of a glowing body of the reference radius, or for the bodies with a radius minus the
    // share of full brightness it starts at.
    const sf::VertexArray& segments() const;
    uint64_t sample_count() const;  // kept, in all trails

private:
    // A body as it was
    struct Sample {
        sf::Vector3<double> position;  // relative to `origin`
        sf::Vector3<double> velocity;  // relative to the reference frame then
        double time_s;                 // trail time
        bool highlighted;
    };
    struct Trail {
        uint32_t body;
        double radius_m;             // its body's, 0 without one: it stands in for the phosphor's
        std::vector<Sample> ring{};  // `count` samples up to the newest, at `newest`
        uint32_t newest = 0;
        uint32_t count = 0;
        uint64_t newest_tick = 0;    // the tick its newest sample was taken at
        bool tracked = true;         // else it fades out
        bool stopping = false;       // tracked until this frame: a last sample at its tick
    };

    std::vector<uint32_t> tracked_bodies;  // sorted
    bool tracking_changed = false;
    bool restarting = false;       // the phosphor starts anew this frame
    std::vector<Trail> trails;     // the biggest bodies' first
    sf::Vector3<double> origin{};  // how far following moved the trails since they were cleared
    double clock_s = 0.0;          // trail time
    double fade_s = 0.0;
    double last_tick_s = 0.0;
    double interval_s = 0.0;       // between ticks, at least
    uint64_t tick = 0;
    uint64_t restart_tick = 0;     // the phosphor's last start, which its stand-ins show up to
    double restart_s = 0.0;
    uint32_t capacity = 0;         // of every ring
    size_t sized_for = 0;          // the trails `capacity` was worked out for
    // What build() draws the lines for: as long as it holds, the phosphor's stand-ins stay where
    // they are
    struct View {
        Disc::View discs;
        sf::Vector2f window_size;
        float margin_px;
        Config::Graphics::ColorMode color_mode;
        double fade_s;
        uint64_t restart_tick;
        sf::Vector3<double> origin;
        Cue::Depth depth;

        bool operator==(const View&) const = default;
    };
    // A sample in camera coordinates, and in the window if it is in front of the near plane, with
    // its depth code and half the trail's width there
    struct Projected {
        Projection::Vec camera;
        sf::Vector2<double> window;
        bool in_front;
        uint16_t depth;
        float half_width_px;
    };
    // The trails that append_lines() draws, where their samples start in `projected`, oldest first,
    // and their light as segments() gives it: reused
    struct Shown {
        const Trail* trail;
        size_t first;
        float light;
    };
    std::vector<Projected> projected;
    std::vector<Shown> shown;
    std::optional<View> drawn;       // what the phosphor's stand-ins were drawn for
    sf::VertexArray lines{sf::PrimitiveType::Lines};
    std::vector<double> line_times;  // per line, its newer end's trail time
    size_t standing_in = 0;          // the first lines, which stand in for the phosphor's trails

    bool reconcile(std::span<const Cue::SizedBody> sized);
    void resize_rings();
    float told_apart(const Trail& trail, const Projection& projection) const;
    // The lines of the trails of the bodies with a radius (`sized`), up to now, or of the others,
    // up to the phosphor's last start
    void append_lines(const sf::VertexArray& vertices, const View& view, bool sized);
    // A trail's sample `back` samples before its newest
    const Sample& sample(const Trail& trail, uint32_t back) const;
};
