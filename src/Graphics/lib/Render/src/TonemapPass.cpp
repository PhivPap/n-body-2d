#include "Render/TonemapPass.hpp"

#include <algorithm>
#include <vector>

#include "Constants/Constants.hpp"
#include "Render/ToneMath.hpp"


namespace {
// The tone-mapped image over the window, as much as its alpha covers it, keeping the window's alpha
const sf::BlendMode over(sf::BlendMode::Factor::One, sf::BlendMode::Factor::OneMinusSrcAlpha,
        sf::BlendMode::Equation::Add, sf::BlendMode::Factor::Zero, sf::BlendMode::Factor::One,
        sf::BlendMode::Equation::Add);
}  // namespace


TonemapPass::TonemapPass(const Sources& sources) {
    using namespace Constants::Graphics;
    std::vector<sf::Glsl::Vec3> density_stops;
    for (const sf::Color color : DENSITY_STOPS) {
        density_stops.emplace_back(color.r / 255.f, color.g / 255.f, color.b / 255.f);
    }
    // The grid's display level: its lines' grey over the black background
    const float grid_level =
            GRID_COLOR.a / 255.f * std::max({GRID_COLOR.r, GRID_COLOR.g, GRID_COLOR.b}) / 255.f;
    for (sf::Shader& each : shaders) {
        each.setUniform("image", sf::Shader::CurrentTexture);
        each.setUniform("highlights", sources.deposits);
        each.setUniform("select_color", sf::Glsl::Vec3(SELECT_COLOR.r / 255.f,
                                                SELECT_COLOR.g / 255.f, SELECT_COLOR.b / 255.f));
        each.setUniform("desaturation", HIGHLIGHT_DESATURATION);
        each.setUniformArray("density_stops", density_stops.data(), density_stops.size());
        each.setUniform("bloom_image", sources.bloom);
        each.setUniform("bloom_strength", BLOOM_STRENGTH);
        each.setUniform("grid_level", grid_level);
    }
    for (sf::Shader* each : shaders.with(WORLD)) {
        each->setUniform("sized", sources.sized);
        each->setUniform("world_trails", sources.world_trails);
    }
    for (sf::Shader* each : shaders.with(DISCS)) {
        each->setUniform("nearest", sources.nearest_discs);
    }
}

// With world trails only while they show, with discs while they do: the others are as they were
// without them
void TonemapPass::prepare(const HdrFrame& frame, const ExposurePass& exposure,
        const sf::Texture& image, bool trails, bool world, bool discs) {
    sf::Shader& tonemap = shaders[(discs ? DISCS : 0) + (world ? WORLD : 0)];
    tonemap.setUniform("tone", ToneMath::softening(frame.stretch, frame.exposure_gain));
    tonemap.setUniform("trails", trails);
    tonemap.setUniform("fade_time", static_cast<float>(frame.trails_fade_s));
    tonemap.setUniform("bloom", frame.bloom);
    exposure.set_white_point(tonemap, frame);
    tonemap.setUniform("density", frame.color_mode == Config::Graphics::ColorMode::DENSITY);
    tonemap.setUniform("frame", static_cast<float>(frame_count++ % 1024));
    shader = &tonemap;
    this->image = &image;
}

void TonemapPass::draw(sf::RenderTarget& window) const {
    if (shader) {
        window.draw(sf::Sprite(*image), drawn_with(*shader, over));
    }
}
