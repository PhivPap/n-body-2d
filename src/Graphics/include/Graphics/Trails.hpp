#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "Graphics/Scene.hpp"
#include "Options/Options.hpp"
#include "Render/Cue.hpp"
#include "Render/WorldTrails.hpp"
#include "SFML/Graphics/VertexArray.hpp"
#include "SFML/System/Vector3.hpp"


// The trails on screen: those kept in the world (WorldTrails), and who has them, and when all of
// them start anew, those that the renderer keeps on screen too
class Trails {
public:
    using Vec = sf::Vector3<double>;

    // Of `n` bodies, few of which have world trails: the `named` ones, and those with a radius,
    // `sized`, which have no others. In a small universe (WORLD_TRAILS_ALL_MAX) every one has.
    Trails(uint64_t n, std::span<const uint32_t> named, std::span<const Cue::SizedBody> sized);

    // So have the selected ones, if they are few (WORLD_TRAILS_SELECTION_MAX)
    void select(std::span<const uint32_t> selected);
    // The bodies that the next frame samples, whose velocities it needs: those with world trails,
    // and those that had them until the last call, whose trails may take a last sample. Until the
    // next select().
    std::span<const uint32_t> next_sampled();

    // As the camera moves (CameraRig::Change): the world trails move along, or are forgotten; and
    // where the trails on screen were drawn from another view, all of them start anew
    void shift(Vec by);
    void clear();
    void restart();
    uint64_t restarts() const;  // so far
    bool take_restart();        // whether they did since the last call: the renderer's have to

    // The frame's world trails, once the scene has its velocities: `time_s` after the last frame,
    // 0 while they stand still, the velocities that they keep relative to `reference`
    void update(const Scene& scene, const Options& options, Vec reference, double time_s);
    const sf::VertexArray& lines() const;  // WorldTrails::segments()

private:
    WorldTrails world;
    std::vector<uint32_t> always;   // those that have world trails whoever is selected
    std::vector<uint32_t> sampled;  // those that have them, then those that had
    size_t having = 0;
    size_t to_sample = 0;
    uint64_t restarts_ = 0;
    bool restarted = false;
};
