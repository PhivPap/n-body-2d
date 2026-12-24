#include "Render/WorldTrailPass.hpp"

#include "Render/FloatTarget.hpp"
#include "Render/ToneMath.hpp"


WorldTrailPass::WorldTrailPass(const sf::Texture& nearest_discs)
        : shaders({"deposit.vert", "segment.geom", "segment.frag"}, &nearest_discs, {"WORLD"}) {}

void WorldTrailPass::resize(sf::Vector2u size) {
    resize_depth_tested_target(trails, size);
}

void WorldTrailPass::set_groups(std::span<const RenderGroup> groups) {
    shaders.set_groups(groups);
}

// The world trails' segments, as the trails show them, newest first: each in front of older light
// where it half covers a pixel (see segment.frag), by a depth test
void WorldTrailPass::draw(const sf::VertexArray& segments, const HdrFrame& frame,
        const ExposurePass& exposure, bool discs) {
    sf::Shader& shader = shaders.prepare(frame, discs);
    shader.setUniform("target_size", sf::Glsl::Vec2(sf::Vector2f(trails.getSize())));
    exposure.set_white_point(shader, frame);
    shader.setUniform("tone", ToneMath::softening(frame.stretch, frame.exposure_gain));
    shader.setUniform("fade_time", static_cast<float>(frame.trails_fade_s));
    draw_depth_tested(trails, segments, drawn_with(shader, Blend::brightest), true);
}

sf::RenderTexture& WorldTrailPass::image() {
    return trails;
}
