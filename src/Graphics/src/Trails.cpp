#include "Graphics/Trails.hpp"

#include <algorithm>
#include <limits>
#include <numeric>
#include <utility>

#include "Constants/Constants.hpp"
#include "Render/Disc.hpp"


Trails::Trails(uint64_t n, std::span<const uint32_t> named, std::span<const Cue::SizedBody> sized) {
    if (n <= Constants::Graphics::WORLD_TRAILS_ALL_MAX) {
        always.resize(n);
        std::iota(always.begin(), always.end(), 0u);
    }
    else {
        always.assign(named.begin(), named.end());
        for (const Cue::SizedBody& body : sized) {
            always.push_back(body.index);
        }
    }
    select({});
}

void Trails::select(std::span<const uint32_t> selected) {
    std::vector<uint32_t> now = always;
    if (selected.size() <= Constants::Graphics::WORLD_TRAILS_SELECTION_MAX) {
        now.insert(now.end(), selected.begin(), selected.end());
    }
    std::sort(now.begin(), now.end());
    now.erase(std::unique(now.begin(), now.end()), now.end());
    world.track(now);
    having = now.size();
    now.insert(now.end(), sampled.begin(),
            sampled.begin() + static_cast<std::ptrdiff_t>(to_sample));
    sampled = std::move(now);
    to_sample = sampled.size();
}

std::span<const uint32_t> Trails::next_sampled() {
    return std::span(sampled).first(std::exchange(to_sample, having));
}

void Trails::shift(Vec by) {
    world.shift(by);
}

void Trails::clear() {
    world.clear();
}

// The renderer's are drawn on screen, where every body would draw a segment across the jump of the
// view. The world trails then stand in for them up to this frame (the bodies with a radius have no
// others).
void Trails::restart() {
    world.restart();
    restarts_++;
    restarted = true;
}

uint64_t Trails::restarts() const {
    return restarts_;
}

bool Trails::take_restart() {
    return std::exchange(restarted, false);
}

// Sampled every frame, and clipped beyond the reach of the widest one's light
void Trails::update(const Scene& scene, const Options& options, Vec reference, double time_s) {
    world.update(scene.vertices(),
            {.positions = scene.positions().data(), .velocities = scene.velocities().data(),
                    .reference = reference, .frame_time_s = time_s,
                    .fade_s = options.trails_fade.count(), .sized = scene.sized()});
    const Disc::View view = scene.disc_view();
    const double reach_px =
            Disc::trail_radius_px(view, std::numeric_limits<double>::infinity()) + 2.0;
    world.build(scene.vertices(), view, sf::Vector2f(scene.window_size()),
            static_cast<float>(reach_px), options.color_mode, scene.depth());
}

const sf::VertexArray& Trails::lines() const {
    return world.segments();
}
