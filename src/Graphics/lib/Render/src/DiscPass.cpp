#include "Render/DiscPass.hpp"

#include "Constants/Constants.hpp"
#include "Render/FloatTarget.hpp"
#include "Render/Shadow.hpp"


DiscPass::DiscPass() {
    set_rings(std::vector<float>(4 * Constants::Graphics::RING_BINS));
    for (sf::Shader& each : light_shader) {
        each.setUniform("nearest", nearest_discs.getTexture());
        each.setUniform("disc_data", disc_data);
        each.setUniform("rings", ring_data);
    }
    depth_shader.setUniform("disc_data", disc_data);
}

void DiscPass::resize(sf::Vector2u size) {
    this->size = size;
    discs_shown = false;
}

void DiscPass::set_groups(std::span<const RenderGroup> groups) {
    light_shader.set_groups(groups);
    const std::vector<sf::Glsl::Vec4> table = style_table(groups);
    depth_shader.setUniformArray("group_style", table.data(), table.size());
}

void DiscPass::set_rings(std::span<const float> covered) {
    using Constants::Graphics::RING_BINS;
    write_float_texture(ring_data,
            {RING_BINS, static_cast<unsigned int>(covered.size() / (4 * RING_BINS))},
            covered.data());
}

void DiscPass::prepare(const Disc::Batch& discs, const HdrFrame& frame) {
    discs_shown = discs.size() > 0;
    if (!discs_shown) {
        return;
    }
    upload(discs);
    // The nearest disc of each pixel: its depth's log2, its coverage and its index, by a depth test
    if (nearest_discs.getSize() != size) {
        resize_depth_tested_target(nearest_discs, size);
    }
    draw_depth_tested(nearest_discs, discs.quads, drawn_with(depth_shader, sf::BlendNone), false);
    sf::Shader& light = light_shader.prepare(frame);
    if (frame.light_count > 0) {
        light.setUniform("light_count", frame.light_count);
        light.setUniformArray("lights", frame.lights.data(), frame.lights.size());
    }
    shader = &light;
}

void DiscPass::draw(sf::RenderTarget& target, const Disc::Batch& discs) const {
    if (discs_shown) {
        target.draw(discs.quads, drawn_with(*shader, Blend::additive));
    }
}

const sf::Texture& DiscPass::nearest() const {
    return nearest_discs.getTexture();
}

bool DiscPass::shown() const {
    return discs_shown;
}

std::vector<float> DiscPass::read_nearest(sf::IntRect rect) {
    return read_pixels(nearest_discs, rect);
}

// The discs' data for their shaders, a row each: their Disc::Batch::data, then their shadows, if
// the batch has them (a lit scene's)
void DiscPass::upload(const Disc::Batch& discs) {
    static_assert(sizeof(sf::Glsl::Vec4) == 4 * sizeof(float));
    const bool shadows = discs.shadows.size() == size_t{discs.size()} * Shadow::DISC_TEXELS;
    texels.clear();
    for (uint32_t k = 0; k < discs.size(); k++) {
        const auto first = discs.data.begin() + k * Disc::DATA_TEXELS;
        texels.insert(texels.end(), first, first + Disc::DATA_TEXELS);
        if (shadows) {
            const auto shadow = discs.shadows.begin() + k * Shadow::DISC_TEXELS;
            texels.insert(texels.end(), shadow, shadow + Shadow::DISC_TEXELS);
        }
    }
    write_float_texture(disc_data,
            {Disc::DATA_TEXELS + (shadows ? Shadow::DISC_TEXELS : 0), discs.size()},
            &texels[0].x);
}
