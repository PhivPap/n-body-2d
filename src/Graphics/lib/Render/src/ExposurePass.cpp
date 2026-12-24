#include "Render/ExposurePass.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "Constants/Constants.hpp"
#include "Render/FloatTarget.hpp"
#include "Render/Lighting.hpp"


ExposurePass::ExposurePass(const sf::Texture& nearest_discs) {
    resize_float_target(histogram, {Constants::Graphics::EXPOSURE_HISTOGRAM_BINS, 1});
    for (sf::RenderTexture& target : white_points) {
        resize_float_target(target, {1, 1});
    }
    for (sf::Shader* shader : reduce_shaders.with(DISCS)) {
        shader->setUniform("nearest", nearest_discs);
    }
    for (sf::Shader& shader : histogram_shaders) {
        shader.setUniform("blocks", blocks.getTexture());
    }
    for (sf::Shader& shader : white_shaders) {
        shader.setUniform("histogram", histogram.getTexture());
    }
    set_rescale(1.0);
}

void ExposurePass::resize(sf::Vector2u size) {
    using Constants::Graphics::EXPOSURE_BLOCK_PX;
    const sf::Vector2u block_count((size.x + EXPOSURE_BLOCK_PX - 1) / EXPOSURE_BLOCK_PX,
            (size.y + EXPOSURE_BLOCK_PX - 1) / EXPOSURE_BLOCK_PX);
    resize_float_target(blocks, block_count);
    block_points.resize(block_count.x * block_count.y);
    snap = true;
}

// The auto white point of this frame's light, all on the GPU: the blocks' brightest light (the
// reduce shader), their histogram, then the white point, followed from the previous one, which is
// kept in absolute terms (rescaled by the gain's change: zooming alone doesn't move it). The
// histogram's bins are centred on the previous white point, so they hold it wherever the light
// goes, and what is beyond them counts at their ends: light that changed by more than half their
// range moves the white point there, and the next frame's bins with it. Nothing floors it: a disc
// near the eye spreads its light thinly over the window, reflected light is ~1e-9 of a star's, a
// body gives less the farther the camera draws back from it, and the exposure follows them down.
// The stars of a lit scene aren't metered (the unmetered circles): they overexpose, as the sun does
// in a photograph of what it lights, and so may the brightest of what they light, the blocks above
// LIT_WHITE_QUANTILE: a planet reflects a million times a small body's light, and metered to
// AUTO_WHITE_QUANTILE, a handful of planets in view left the belts and rings around them black. A
// body at its real size is a surface, though, which loses its shading overexposed: with discs the
// frame meters (HdrFrame::disc_white_share above 0) the light on them has a histogram of its own,
// and the white point goes that share of the way up to theirs. The points of a belt behind a planet
// light a thousand times its blocks, and their brightest fiftieth held none of it. Where the white
// point jumps to the measured one, it is measured EXPOSURE_SNAP_PASSES times, each centred on the
// last, so that it is there in one frame from anywhere. Uniforms are set only when they change:
// every setUniform() syncs with NVIDIA's threaded driver.
void ExposurePass::measure(const sf::RenderTexture& light, const HdrFrame& frame, bool discs) {
    using namespace Constants::Graphics;
    const float its_quantile = frame.reflected ? LIT_WHITE_QUANTILE : AUTO_WHITE_QUANTILE;
    if (its_quantile != quantile) {
        quantile = its_quantile;
        for (sf::Shader& shader : white_shaders) {
            shader.setUniform("quantile", quantile);
        }
    }
    const bool rescaled = frame.exposure_gain != exposure_gain;
    if (rescaled) {
        set_rescale(exposure_gain / frame.exposure_gain);
        exposure_gain = frame.exposure_gain;
    }
    // The discs' own white point only where it counts: its histogram and the white point's pass
    // are the plain ones otherwise
    const bool with_discs = discs && frame.disc_white_share > 0.f;
    if (with_discs && frame.disc_white_share != disc_share) {
        disc_share = frame.disc_white_share;
        white_shaders[DISCS].setUniform("disc_share", disc_share);
    }
    sf::Shader& reduce =
            reduce_shaders[(discs ? DISCS : 0) + (frame.unmetered_count > 0 ? UNMETERED : 0)];
    reduce.setUniform("image", light.getTexture());
    reduce.setUniform("image_size", sf::Glsl::Ivec2(sf::Vector2i(light.getSize())));
    if (frame.unmetered_count > 0) {  // in the image's pixels, y up
        std::array<sf::Glsl::Vec3, Lighting::UNMETERED_MAX> circles{};
        for (int k = 0; k < frame.unmetered_count; k++) {
            const sf::Glsl::Vec3& c = frame.unmetered[k];
            circles[k] = {c.x, static_cast<float>(light.getSize().y) - c.y, c.z};
        }
        reduce.setUniform("unmetered_count", frame.unmetered_count);
        reduce.setUniformArray("unmetered", circles.data(), circles.size());
    }
    blocks.draw(sf::RectangleShape(sf::Vector2f(blocks.getSize())),
            drawn_with(reduce, sf::BlendNone));
    blocks.display();

    sf::Shader& white_shader = white_shaders[with_discs ? DISCS : 0];
    const size_t histograms = with_discs ? 2 : 1;
    for (size_t k = 0; k < histograms; k++) {
        histogram_shaders[k].setUniform("blocks_size",
                sf::Glsl::Ivec2(sf::Vector2i(blocks.getSize())));
    }
    const double adapt_s = std::chrono::duration<double>(EXPOSURE_ADAPT_TIME).count();
    white_shader.setUniform("adapt",
            static_cast<float>(1.0 - std::exp(-frame.frame_time_s / adapt_s)));
    white_shader.setUniform("snap", snap);
    const int passes = snap ? EXPOSURE_SNAP_PASSES : 1;
    for (int pass = 0; pass < passes; pass++) {
        white_shader.setUniform("previous", white_points[current].getTexture());
        histogram.clear(sf::Color::Transparent);
        for (size_t k = 0; k < histograms; k++) {
            histogram_shaders[k].setUniform("previous", white_points[current].getTexture());
            histogram.draw(block_points, drawn_with(histogram_shaders[k], Blend::additive));
        }
        histogram.display();
        current = 1 - current;
        white_points[current].draw(sf::RectangleShape({1.f, 1.f}),
                drawn_with(white_shader, sf::BlendNone));
        white_points[current].display();
        if (rescaled && pass == 0) {  // the white point is in this frame's light from here on
            set_rescale(1.0);
        }
    }
    snap = false;
}

void ExposurePass::set_white_point(sf::Shader& shader, const HdrFrame& frame) const {
    shader.setUniform("exposure", white_points[current].getTexture());
    shader.setUniform("locked_white", frame.locked_white.value_or(0.f));
    shader.setUniform("ev_scale", static_cast<float>(std::exp2(frame.exposure_ev)));
}

float ExposurePass::read_white_point() {
    return read_pixels(white_points[current], {{0, 0}, {1, 1}}).at(0);
}

// The previous white point times this is in the frame's light: the gain's change
void ExposurePass::set_rescale(double rescale) {
    for (sf::Shader& shader : white_shaders) {
        shader.setUniform("rescale", static_cast<float>(rescale));
    }
    for (ShaderVariants* shaders : {&histogram_shaders, &white_shaders}) {
        for (sf::Shader& shader : *shaders) {
            shader.setUniform("shift", static_cast<float>(std::log2(rescale)));
        }
    }
}
