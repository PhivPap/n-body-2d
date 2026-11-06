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


// Trails kept in the world rather than on screen: those of the tracked bodies (the named ones and
// a small selection, or a small universe's), so that they survive the camera's moves. The
// renderer's phosphor keeps every body's trail on screen until the camera moves (restart()): these
// stand in for what it lost of the tracked bodies' trails, up to that frame, and the phosphor
// draws them on from there. So no trail shows twice, and once the camera has been still for the
// fade time, the phosphor draws them all again. Each keeps its body's positions, its velocities
// relative to the reference frame then and whether it was highlighted, in a ring of its own, for
// the fade time: sampled at least WORLD_TRAIL_SAMPLE_INTERVAL of trail time apart (real time,
// which stands still while paused), all at once (a tick), while the newest samples move up to the
// frame the phosphor starts anew. The rings hold WORLD_TRAIL_SAMPLES_MAX samples in all, further
// apart where more would be needed. A body no longer tracked keeps its trail until it fades. A
// view's lines are kept as long as it holds, only older.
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
    };

    // The bodies to track from now on: indices into the vertices, without duplicates
    void track(std::vector<uint32_t> bodies);
    // The phosphor starts anew with the next frame: the trails show up to it
    void restart();
    // Moves every trail by `delta`, as the view moves while following the selection
    void shift(sf::Vector3<double> delta);
    // Forgets every trail and every shift: the tracked bodies start anew
    void clear();
    // Samples the tracked bodies if due or if one starts or stops being tracked, else moves their
    // newest samples up to now if the phosphor starts anew, and drops what faded. `vertices`: the
    // bodies' highlights.
    void update(const sf::VertexArray& vertices, const Frame& frame);
    // The frame's trail segments through the projection of `discs` (see segments()), cut at its
    // near plane and clipped to the window grown by `margin_px`, with the depth codes of `depth`
    // and the cues of the bodies with a radius (`sized`, by index), which `discs` tells where they
    // would be drawn at their real size
    void build(const sf::VertexArray& vertices, const Disc::View& discs,
            sf::Vector2f window_size, float margin_px, Config::Graphics::ColorMode color_mode,
            const Cue::Depth& depth, std::span<const Cue::SizedBody> sized);
    // Lines from where a body was to where it was next, up to the phosphor's last start, newest
    // first, both ends with the latter's render group, highlight and size cue (BodyVertex), its
    // light per pixel where its body would be drawn at its real size then (its disc's: Disc.hpp),
    // each end with its depth code (the shaders' cue takes the newer end's), and in their texture
    // coordinates its speed (Speed: x) or its velocity along the line of sight (Doppler: y), and
    // the line's age (seconds, its newer end's: y, or x in Doppler)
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
    std::vector<Trail> trails;
    sf::Vector3<double> origin{};  // how far following moved the trails since they were cleared
    double clock_s = 0.0;          // trail time
    double fade_s = 0.0;
    double last_tick_s = 0.0;
    double interval_s = 0.0;       // between ticks, at least
    uint64_t tick = 0;
    uint64_t restart_tick = 0;     // the phosphor's last start, which the trails show up to
    double restart_s = 0.0;
    uint32_t capacity = 0;         // of every ring
    size_t sized_for = 0;          // the trails `capacity` was worked out for
    // What build() drew the lines for: as long as it holds, they stay where they are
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
    // its cues' codes
    struct Projected {
        Projection::Vec camera;
        sf::Vector2<double> window;
        bool in_front;
        uint16_t depth;
        uint8_t size;
    };
    // Every trail's samples up to the phosphor's start, oldest first, from first_projected[trail]
    // on: build()'s, reused
    std::vector<Projected> projected;
    std::vector<size_t> first_projected;
    std::optional<View> drawn;       // what `lines` were drawn for
    sf::VertexArray lines{sf::PrimitiveType::Lines};
    std::vector<double> line_times;  // per line, its newer end's trail time

    bool reconcile();
    void resize_rings();
    // A trail's sample `back` samples before its newest
    const Sample& sample(const Trail& trail, uint32_t back) const;
};
