#include "Render/HdrRenderer.hpp"

#include <GL/gl.h>

#include "Render/FloatTarget.hpp"


HdrRenderer::HdrRenderer(sf::Vector2u size) {
    glEnable(GL_PROGRAM_POINT_SIZE);
    glEnable(GL_POINT_SPRITE);  // gl_PointCoord is undefined without it (compatibility profile)
    resize(size);
    set_groups({});
}

void HdrRenderer::resize(sf::Vector2u size) {
    if (size.x == 0 || size.y == 0) {
        return;
    }
    resize_float_target(deposits, size);
    resize_float_target(swept, size);
    disc_pass.resize(size);
    phosphor.resize(size);
    world_trails.resize(size);
    exposure.resize(size);
    bloom.resize(size);
}

void HdrRenderer::reset_trails() {
    phosphor.reset();
}

void HdrRenderer::set_groups(std::span<const RenderGroup> groups) {
    points.set_groups(groups);
    disc_pass.set_groups(groups);
    phosphor.set_groups(groups);
    world_trails.set_groups(groups);
}

void HdrRenderer::set_rings(std::span<const float> covered) {
    disc_pass.set_rings(covered);
}

// The bodies without a radius first, whose light the phosphor keeps, from `deposits` while it holds
// theirs alone; then those with one, whose trails are the world trails
void HdrRenderer::render(const sf::VertexArray& bodies, const Frame& frame,
        const sf::VertexArray& world_segments, const Disc::Batch& discs) {
    const bool occluded = discs.size() > 0;
    phosphor.prepare(bodies, frame, occluded);
    sf::Shader& point_shader = points.prepare(frame, occluded);
    set_splats(point_shader, frame);
    const sf::RenderStates point_states = drawn_with(point_shader, Blend::additive);
    disc_pass.prepare(discs, frame);
    deposits.clear(sf::Color::Transparent);
    deposits.draw(bodies, point_states);
    deposits.display();

    const bool trailing = frame.trails_fade_s > 0.0;
    image = trailing ? &phosphor.draw(frame, exposure, swept) : &deposits;

    const bool sized = occluded || discs.points.getVertexCount() > 0;
    const auto draw_sized = [&](sf::RenderTexture& target) {
        disc_pass.draw(target, discs);
        target.draw(discs.points, point_states);
        target.display();
    };
    if (sized) {
        draw_sized(deposits);
    }
    // This frame's light, trails aside, sets the exposure and glows: both sample it smoothly, the
    // other passes 1:1
    deposits.setSmooth(true);
    exposure.measure(deposits, frame, occluded);
    if (frame.bloom) {
        bloom.draw(deposits, frame, exposure);
    }
    deposits.setSmooth(false);

    // The light of the bodies with a radius alone, which the tonemap adds to the phosphor's, in the
    // segments' buffer, which the phosphor is done with; and the world trails
    const bool world = trailing && (sized || world_segments.getVertexCount() > 0);
    if (world) {
        swept.clear(sf::Color::Transparent);
        draw_sized(swept);
        world_trails.draw(world_segments, frame, exposure, occluded);
    }
    tonemap.prepare(frame, exposure, image->getTexture(), trailing, world, occluded);
}

const sf::Texture* HdrRenderer::disc_cover() const {
    return disc_pass.shown() ? &disc_pass.nearest() : nullptr;
}

void HdrRenderer::present(sf::RenderTarget& window) {
    tonemap.draw(window);
}

void HdrRenderer::draw(sf::RenderTarget& window, const sf::VertexArray& bodies,
        const Frame& frame, const sf::VertexArray& world_segments, const Disc::Batch& discs) {
    render(bodies, frame, world_segments, discs);
    present(window);
}

void HdrRenderer::draw(sf::RenderTarget& window, const sf::VertexArray& bodies,
        const Frame& frame, const sf::VertexArray& world_segments) {
    static const Disc::Batch none;
    draw(window, bodies, frame, world_segments, none);
}

void HdrRenderer::draw(sf::RenderTarget& window, const sf::VertexArray& bodies,
        const Frame& frame) {
    static const sf::VertexArray none;
    draw(window, bodies, frame, none);
}

// Without discs in the frame, plain lines: nothing hides them
void HdrRenderer::draw_lines(sf::RenderTarget& window, const sf::VertexArray& lines,
        const Projection& projection) {
    if (lines.getVertexCount() == 0) {
        return;
    }
    if (disc_pass.shown()) {
        line_pass.draw(window, lines, projection);
    }
    else {
        window.draw(lines);
    }
}

float HdrRenderer::read_white_point() {
    return exposure.read_white_point();
}

std::vector<float> HdrRenderer::read_image(sf::IntRect rect) {
    return read_pixels(*image, rect);
}

std::vector<float> HdrRenderer::read_bloom(sf::IntRect rect) {
    return read_pixels(bloom.glow(), rect);
}

std::vector<float> HdrRenderer::read_world_trails(sf::IntRect rect) {
    return read_pixels(world_trails.image(), rect);
}

std::vector<float> HdrRenderer::read_nearest_discs(sf::IntRect rect) {
    return disc_pass.read_nearest(rect);
}
