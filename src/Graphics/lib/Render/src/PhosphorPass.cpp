#include "Render/PhosphorPass.hpp"

#include <stdexcept>

#include "Render/BodyVertices.hpp"
#include "Render/FloatTarget.hpp"
#include "Render/ToneMath.hpp"


PhosphorPass::PhosphorPass(const sf::Texture& deposits, const sf::Texture& swept,
        const sf::Texture& nearest_discs)
        : segment_shaders({"deposit.vert", "segment.geom", "segment.frag"}, &nearest_discs) {
    if (!segment_buffer.create(2)) {  // grows with the segments
        throw std::runtime_error("Failed to create the trail segments' buffer");
    }
    trail_shader.setUniform("trails", sf::Shader::CurrentTexture);
    trail_shader.setUniform("deposits", deposits);
    trail_shader.setUniform("swept", swept);
}

void PhosphorPass::resize(sf::Vector2u size) {
    for (sf::RenderTexture& target : trails) {
        resize_float_target(target, size);
    }
    reset();
}

void PhosphorPass::reset() {
    cleared = true;
}

void PhosphorPass::set_groups(std::span<const RenderGroup> groups) {
    segment_shaders.set_groups(groups);
    for (size_t k = 0; k < group_drawn.size(); k++) {
        group_drawn[k] = k < groups.size() && groups[k].visible && groups[k].brightness > 0.f;
    }
}

// While trails run, the segments from where the bodies were last frame: none on the first frame
// of trails, or after they were reset (the view jumped), or while paused. Uploaded before the
// frame's first pass: sent with their draw, right after the bodies', they left the GPU waiting for
// the driver's copy between the two, in the renderer's time, which cost saturn-rings (250k segments
// a frame) 3% of its simulation's steps at 100 FPS.
void PhosphorPass::prepare(const sf::VertexArray& bodies, const HdrFrame& frame, bool discs) {
    segments.clear();
    if (frame.trails_fade_s <= 0.0) {
        reset();  // they start anew when turned on
        return;
    }
    if (cleared) {
        previous_valid = false;
    }
    if (frame.paused) {
        return;
    }
    if (previous_valid && previous.size() == bodies.getVertexCount()) {
        append_trail_segments(bodies, group_drawn, previous, segments);
    }
    else {
        previous.resize(bodies.getVertexCount());
        for (size_t i = 0; i < previous.size(); i++) {
            previous[i] = bodies[i].position;
        }
    }
    previous_valid = true;
    if (segments.getVertexCount() > 0) {
        if (!segment_buffer.update(&segments[0], segments.getVertexCount(), 0)) {
            throw std::runtime_error("Failed to upload the trail segments");
        }
        segment_shader = &segment_shaders.prepare(frame, discs);
        set_splats(*segment_shader, frame);
    }
}

// The previous trails, aged, taken where this frame's light or trail segments take over, see
// trail.frag
sf::RenderTexture& PhosphorPass::draw(const HdrFrame& frame, const ExposurePass& exposure,
        sf::RenderTexture& swept) {
    swept.clear(sf::Color::Transparent);
    if (segments.getVertexCount() > 0) {
        segment_shader->setUniform("target_size", sf::Glsl::Vec2(sf::Vector2f(swept.getSize())));
        swept.draw(segment_buffer, 0, segments.getVertexCount(),
                drawn_with(*segment_shader, Blend::brightest));
    }
    swept.display();

    sf::RenderTexture& last = trails[current];
    if (cleared) {
        last.clear(sf::Color::Transparent);
        last.display();
        cleared = false;
    }
    current = 1 - current;
    sf::RenderTexture& next = trails[current];
    exposure.set_white_point(trail_shader, frame);
    trail_shader.setUniform("tone", ToneMath::softening(frame.stretch, frame.exposure_gain));
    trail_shader.setUniform("frame_time",
            frame.paused ? 0.f : static_cast<float>(frame.frame_time_s));
    trail_shader.setUniform("fade_time", static_cast<float>(frame.trails_fade_s));
    next.draw(sf::Sprite(last.getTexture()), drawn_with(trail_shader, sf::BlendNone));
    next.display();
    return next;
}
