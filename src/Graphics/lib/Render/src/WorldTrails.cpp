#include "Render/WorldTrails.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

#include "Constants/Constants.hpp"
#include "Render/BodyVertex.hpp"


namespace {
using Point = sf::Vector2<double>;
}  // namespace


void WorldTrails::track(std::vector<uint32_t> bodies) {
    std::sort(bodies.begin(), bodies.end());
    tracked_bodies = std::move(bodies);
    tracking_changed = true;
}

void WorldTrails::restart() {
    restarting = true;
}

void WorldTrails::shift(sf::Vector3<double> delta) {
    origin += delta;
}

void WorldTrails::clear() {
    trails.clear();
    tracking_changed = true;
    origin = {};
    drawn = std::nullopt;
    lines.clear();
    line_times.clear();
    standing_in = 0;
}

void WorldTrails::update(const sf::VertexArray& vertices, const Frame& frame) {
    if (!(frame.fade_s > 0.0)) {  // trails off: they start anew, as the phosphor does
        clear();
        restarting = false;
        fade_s = 0.0;
        return;
    }
    clock_s += frame.frame_time_s;
    const bool changed = tracking_changed && reconcile(frame.sized);
    tracking_changed = false;
    if (changed || frame.fade_s != fade_s || trails.size() != sized_for) {
        fade_s = frame.fade_s;
        resize_rings();
    }
    const auto sample_now = [&](uint32_t body) {
        return Sample{.position = frame.positions[body] - origin,
                .velocity = frame.velocities[body] - frame.reference, .time_s = clock_s,
                .highlighted = BodyVertex::highlighted(vertices[body])};
    };
    if (changed || clock_s - last_tick_s >= interval_s) {
        tick++;
        last_tick_s = clock_s;
        for (Trail& trail : trails) {
            if (trail.tracked || trail.stopping) {
                const auto size = static_cast<uint32_t>(trail.ring.size());
                trail.newest = trail.count == 0 || trail.newest + 1 == size ? 0 : trail.newest + 1;
                trail.ring[trail.newest] = sample_now(trail.body);
                trail.count = std::min(trail.count + 1, size);
                trail.newest_tick = tick;
                trail.stopping = false;
            }
        }
    }
    else {
        // Before a sample is due, the newest ones of the trails drawn up to now move up to it: the
        // bodies' with a radius every frame, the others' as the phosphor starts anew, so that they
        // meet it there and still span the fade time while the camera moves every frame, at any
        // frame rate and while paused
        for (Trail& trail : trails) {
            if (trail.tracked && trail.count > 0 && (trail.radius_m > 0.0 || restarting)) {
                trail.ring[trail.newest] = sample_now(trail.body);
            }
        }
        if (restarting) {
            drawn = std::nullopt;
        }
    }
    if (restarting) {
        restart_tick = tick;
        restart_s = clock_s;
        restarting = false;
    }
    // Every trail keeps one sample that faded, which its oldest segment that shows starts at, and
    // one no longer tracked goes once its newest faded
    for (Trail& trail : trails) {
        while (trail.count >= 2 && clock_s - sample(trail, trail.count - 2).time_s >= fade_s) {
            trail.count--;
        }
    }
    std::erase_if(trails, [this](const Trail& trail) {
        return !trail.tracked && (trail.count == 0 || clock_s - sample(trail, 0).time_s >= fade_s);
    });
}

void WorldTrails::build(const sf::VertexArray& vertices, const Disc::View& discs,
        sf::Vector2f window_size, float margin_px, Config::Graphics::ColorMode color_mode,
        const Cue::Depth& depth) {
    const View view{.discs = discs, .window_size = window_size, .margin_px = margin_px,
            .color_mode = color_mode, .fade_s = fade_s, .restart_tick = restart_tick,
            .origin = origin, .depth = depth};
    lines.resize(2 * standing_in);
    line_times.resize(standing_in);
    // What stands in for the phosphor's trails ends at its last start: faded too, with the camera
    // still
    if (!(clock_s - restart_s < fade_s)) {
        lines.clear();
        line_times.clear();
        drawn = std::nullopt;
    }
    // Drawn for the same view: only older, the oldest (last) gone once faded
    else if (drawn == view) {
        while (!line_times.empty() && !(clock_s - line_times.back() < fade_s)) {
            line_times.pop_back();
        }
        lines.resize(2 * line_times.size());
        // The age in the newer end's x in Doppler, else in its y
        const bool doppler = color_mode == Config::Graphics::ColorMode::DOPPLER;
        for (size_t k = 0; k < line_times.size(); k++) {
            sf::Vector2f& newer = lines[2 * k + 1].texCoords;
            (doppler ? newer.x : newer.y) = static_cast<float>(clock_s - line_times[k]);
        }
    }
    else {
        drawn = view;
        lines.clear();
        line_times.clear();
        append_lines(vertices, view, false);
    }
    standing_in = line_times.size();
    append_lines(vertices, view, true);
}

void WorldTrails::append_lines(const sf::VertexArray& vertices, const View& view, bool sized) {
    using ColorMode = Config::Graphics::ColorMode;
    const Projection& projection = view.discs.projection;
    const Cue::Depth& depth = view.depth;
    const uint64_t last_tick = sized ? tick : restart_tick;
    // Every sample once, up to that tick, of the trails with a line to show: its camera coordinates
    // and, if in front of the near plane, its window position, its depth code at its distance from
    // the eye, and the trail's width where its body was
    projected.clear();
    shown.clear();
    const bool perspective = projection.kind == Projection::Kind::PERSPECTIVE;
    for (const Trail& trail : trails) {
        const uint64_t newer = trail.newest_tick > last_tick ? trail.newest_tick - last_tick : 0;
        if ((trail.radius_m > 0.0) != sized || newer + 2 > trail.count) {
            continue;
        }
        const uint8_t size = BodyVertex::size(vertices[trail.body]);
        const float light =
                sized ? -told_apart(trail, projection) : std::exp2(Cue::size_log2(size));
        if (light == 0.f && !sample(trail, 0).highlighted) {  // not told apart, or unlit
            continue;
        }
        shown.push_back({&trail, projected.size(), light});
        for (uint64_t back = trail.count; back-- > newer;) {
            const Sample& at = sample(trail, static_cast<uint32_t>(back));
            const Projection::Vec c = projection.to_camera(at.position + origin);
            const bool in_front = !perspective || c.z >= projection.near_m;
            const Projection::Vec w = in_front ? projection.camera_to_window(c) : c;
            const double radius_px =
                    sized ? Disc::radius_px(projection, c, trail.radius_m) : 0.0;
            projected.push_back({c, {w.x, w.y}, in_front,
                    depth.active ? depth.code(c, trail.radius_m) : Cue::DEPTH_NEUTRAL,
                    static_cast<float>(Disc::trail_radius_px(view.discs, radius_px))});
        }
    }
    const float margin_px = view.margin_px;
    const Point lo(-margin_px, -margin_px);
    const Point hi(view.window_size.x + margin_px, view.window_size.y + margin_px);
    const auto inside = [&](Point p) {
        return p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y;
    };
    // The line from p0 to p1, ending at `sample` of `body`, `age_s` old: cut at the near plane
    // (camera coordinates) and clipped to the window if they leave it. Its older end has its own
    // depth code (the cut's at the near plane), which only the discs' occlusion reads.
    const auto append = [&](const Projected& p0, const Projected& p1, const Sample& sample,
                                uint32_t body, float light, double age_s) {
        Point a = p0.window, b = p1.window;
        uint16_t older_depth = p0.depth;
        if (!p0.in_front || !p1.in_front) {
            if (!p0.in_front && !p1.in_front) {
                return;
            }
            const Projection::Vec c0 = p0.camera, c1 = p1.camera;
            const Projection::Vec cut_camera =
                    c0 + (projection.near_m - c0.z) / (c1.z - c0.z) * (c1 - c0);
            const Projection::Vec cut = projection.camera_to_window(cut_camera);
            (p0.in_front ? b : a) = {cut.x, cut.y};
            if (!p0.in_front && depth.active) {
                older_depth = depth.code(cut_camera);
            }
        }
        if (a == b || !std::isfinite(a.x + a.y + b.x + b.y)) {
            return;
        }
        if (!inside(a) || !inside(b)) {
            const auto part = clip_segment(a, b, lo, hi);
            if (!part) {
                return;
            }
            const Point d = b - a;
            b = a + part->second * d;
            a += part->first * d;
        }
        double value = 0.0;
        if (view.color_mode == ColorMode::SPEED) {
            value = std::sqrt(sample.velocity.dot(sample.velocity));
        }
        else if (view.color_mode == ColorMode::DOPPLER) {
            value = sample.velocity.dot(projection.line_of_sight(sample.position + origin));
        }
        sf::Vertex vertex;
        BodyVertex::set_group(vertex, BodyVertex::group(vertices[body]));
        BodyVertex::set_highlight(vertex, sample.highlighted);
        BodyVertex::set_depth(vertex, older_depth);
        vertex.texCoords = {p1.half_width_px, light};
        vertex.position = sf::Vector2f(a);
        lines.append(vertex);
        BodyVertex::set_depth(vertex, p1.depth);
        const auto age = static_cast<float>(age_s), velocity = static_cast<float>(value);
        vertex.texCoords = view.color_mode == ColorMode::DOPPLER ? sf::Vector2f(age, velocity)
                                                                 : sf::Vector2f(velocity, age);
        vertex.position = sf::Vector2f(b);
        lines.append(vertex);
        line_times.push_back(sample.time_s);
    };

    // Those of the bodies with a radius lie under the lines before them: the selection's first,
    // then the biggest bodies', and those of bodies alike, as all of the others, tick by tick, the
    // newest first
    const auto selected = [this](const Shown& its) { return sample(*its.trail, 0).highlighted; };
    if (sized) {
        std::stable_partition(shown.begin(), shown.end(), selected);
    }
    for (auto first = shown.begin(), last = first; first != shown.end(); first = last) {
        uint64_t oldest_tick = UINT64_MAX;  // that lines end at
        while (last != shown.end() && last->trail->radius_m == first->trail->radius_m
                && (!sized || selected(*last) == selected(*first))) {
            oldest_tick = std::min(oldest_tick, last->trail->newest_tick + 2 - last->trail->count);
            ++last;
        }
        for (uint64_t at = last_tick; at >= oldest_tick && at > 0; at--) {
            for (auto its = first; its != last; ++its) {
                const Trail& trail = *its->trail;
                if (at > trail.newest_tick || trail.newest_tick - at + 1 >= trail.count) {
                    continue;
                }
                const auto back = static_cast<uint32_t>(trail.newest_tick - at);
                const Sample& newer = sample(trail, back);
                const double age_s = clock_s - newer.time_s;
                if (age_s < fade_s) {
                    const size_t j = its->first + trail.count - 1 - back;
                    append(projected[j - 1], projected[j], newer, trail.body, its->light, age_s);
                }
            }
        }
    }
}

// How brightly the trail of a body with a radius starts: fully, but for one too close on screen to
// the bigger body it goes round to be told apart from it (TRAIL_APART_PX), whose trail is left to
// that one's, unless it's selected. That body is the bigger one that looks the largest from it, as
// its planet does from a moon, whatever other moons pass by.
float WorldTrails::told_apart(const Trail& trail, const Projection& projection) const {
    using Constants::Graphics::TRAIL_APART_PX;
    const Sample& now = sample(trail, 0);
    if (now.highlighted) {
        return 1.f;
    }
    double largest = 0.0, apart_sq = std::numeric_limits<double>::infinity();
    for (const Trail& bigger : trails) {
        if (&bigger == &trail) {
            break;
        }
        const sf::Vector3<double> offset = sample(bigger, 0).position - now.position;
        const double d_sq = offset.dot(offset);
        const double looks = bigger.radius_m * bigger.radius_m / d_sq;
        if (looks > largest) {
            largest = looks;
            apart_sq = d_sq;
        }
    }
    const double px = std::sqrt(apart_sq) * projection.scale_at(now.position + origin);
    const double t = std::clamp((px - TRAIL_APART_PX.first)
                                        / (TRAIL_APART_PX.second - TRAIL_APART_PX.first),
            0.0, 1.0);
    return static_cast<float>(t * t * (3.0 - 2.0 * t));
}

const sf::VertexArray& WorldTrails::segments() const {
    return lines;
}

uint64_t WorldTrails::sample_count() const {
    uint64_t count = 0;
    for (const Trail& trail : trails) {
        count += trail.count;
    }
    return count;
}

// Trails of bodies no longer tracked fade out, and tracked bodies without a trail get one: whether
// anything changed
bool WorldTrails::reconcile(std::span<const Cue::SizedBody> sized) {
    bool changed = false;
    std::vector<uint32_t> with_trails;
    for (Trail& trail : trails) {
        if (!trail.tracked) {
            continue;
        }
        if (std::binary_search(tracked_bodies.begin(), tracked_bodies.end(), trail.body)) {
            with_trails.push_back(trail.body);
            continue;
        }
        trail.tracked = false;
        trail.stopping = true;
        changed = true;
    }
    std::sort(with_trails.begin(), with_trails.end());
    for (const uint32_t body : tracked_bodies) {
        if (!std::binary_search(with_trails.begin(), with_trails.end(), body)) {
            const Cue::SizedBody* its = Cue::find_sized(sized, body);
            trails.push_back({.body = body, .radius_m = its ? its->radius_m : 0.0});
            changed = true;
        }
    }
    std::stable_sort(trails.begin(), trails.end(),
            [](const Trail& a, const Trail& b) { return a.radius_m > b.radius_m; });
    return changed;
}

// Every ring as long as it takes to span the fade time and one sample before, or the share of
// WORLD_TRAIL_SAMPLES_MAX its trail gets, sampled further apart then; each keeps its newest samples
void WorldTrails::resize_rings() {
    using namespace Constants::Graphics;
    const double least_interval_s =
            std::chrono::duration<double>(WORLD_TRAIL_SAMPLE_INTERVAL).count();
    const auto needed = static_cast<uint64_t>(std::ceil(fade_s / least_interval_s)) + 2;
    const uint64_t share =
            std::max<uint64_t>(3, WORLD_TRAIL_SAMPLES_MAX / std::max<size_t>(trails.size(), 1));
    capacity = static_cast<uint32_t>(std::min(needed, share));
    interval_s = capacity < needed ? fade_s / (capacity - 2) : least_interval_s;
    for (Trail& trail : trails) {
        if (trail.ring.size() != capacity) {
            std::vector<Sample> ring(capacity);
            const uint32_t kept = std::min(trail.count, capacity);
            for (uint32_t back = 0; back < kept; back++) {
                ring[kept - 1 - back] = sample(trail, back);
            }
            trail.ring = std::move(ring);
            trail.count = kept;
            trail.newest = kept > 0 ? kept - 1 : 0;
        }
    }
    sized_for = trails.size();
}

const WorldTrails::Sample& WorldTrails::sample(const Trail& trail, uint32_t back) const {
    const auto size = static_cast<uint32_t>(trail.ring.size());
    return trail.ring[trail.newest >= back ? trail.newest - back : trail.newest + size - back];
}
