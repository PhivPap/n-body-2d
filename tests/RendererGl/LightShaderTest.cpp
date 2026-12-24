#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <random>
#include <vector>

#include "Constants/Constants.hpp"
#include "Render/ToneMath.hpp"
#include "RendererGlTest.hpp"


namespace {
void test_deposits(HdrRenderer& renderer, sf::RenderTexture& window) {
    using namespace Constants::Graphics;
    const sf::Color blue(0xc4, 0xd6, 0xff);
    const sf::Vector3f unit_blue = Colors::unit_luminance(Colors::to_linear(blue));
    std::vector<RenderGroup> groups(MAX_RENDER_GROUPS, group(sf::Color::White, 1.f, false));
    groups[0] = group(blue, 2.f);
    groups[1] = group(blue, 1.f, false);
    renderer.set_groups(std::vector(groups.begin(), groups.begin() + 2));
    std::vector<Body> bodies = {{.pos = {5.5f, 5.5f}, .group = 0},
            {.pos = {7.5f, 5.5f}, .group = 1},
            {.pos = {9.5f, 5.5f}, .group = 0, .highlight = true},
            {.pos = {11.5f, 5.5f}, .group = 255}};
    renderer.draw(window, vertices(bodies), frame());
    CHECK(near(pixel(renderer, 5, 5), 2.f * unit_blue, 1e-5f));
    CHECK(pixel(renderer, 7, 5) == sf::Vector3f());  // hidden
    const sf::Vector3f select = Colors::unit_luminance(Colors::to_linear(SELECT_COLOR));
    CHECK(near(pixel(renderer, 9, 5), 2.f * select, 1e-5f));
    CHECK(alpha(renderer, 9, 5) == 1.f && alpha(renderer, 5, 5) == 0.f);  // the selection's
    CHECK(pixel(renderer, 11, 5) == sf::Vector3f());  // group 255 reads the last, unused, entry
    groups[MAX_RENDER_GROUPS - 1] = group(sf::Color::Red, 3.f);
    renderer.set_groups(groups);
    renderer.draw(window, vertices(bodies), frame());
    const sf::Vector3f unit_red = Colors::unit_luminance(Colors::to_linear(sf::Color::Red));
    CHECK(near(pixel(renderer, 11, 5), 3.f * unit_red, 1e-5f));
    // White mode: every body alike, the highlight aside
    renderer.draw(window, vertices(bodies), frame(ColorMode::WHITE));
    CHECK(near(pixel(renderer, 5, 5), {1.f, 1.f, 1.f}, 1e-5f));
    CHECK(pixel(renderer, 7, 5) == sf::Vector3f());
    CHECK(near(pixel(renderer, 9, 5), select, 1e-5f));

    // A tent splat's weights sum to 1 wherever the body is
    renderer.set_groups(std::vector{group(sf::Color::White)});
    std::mt19937 random(5);
    std::uniform_real_distribution<float> offset(0.f, 1.f);
    float worst = 0.f;
    for (int k = 0; k < 20; k++) {
        const sf::Vector2f pos(100.f + offset(random), 80.f + offset(random));
        renderer.draw(window, vertices({{.pos = pos}}), frame(ColorMode::WHITE));
        worst = std::max(worst, std::abs(luminance_around(renderer, 100, 80, 2) - 1.f));
    }
    CHECK(worst < 1e-5f);
    // A disc: its area in pixels, each fully lit inside
    HdrRenderer::Frame disc = frame(ColorMode::WHITE);
    disc.body_diameter_px = 9;
    renderer.draw(window, vertices({{.pos = {100.3f, 80.6f}}}), disc);
    const float area = std::numbers::pi_v<float> * 4.5f * 4.5f;
    CHECK(std::abs(luminance_around(renderer, 100, 80, 7) / area - 1.f) < 0.03f);
    CHECK(near(pixel(renderer, 100, 80), {1.f, 1.f, 1.f}, 1e-5f));
}

// The depth code of a body 2^log2_ratio times nearer than the target
uint16_t nearer(float log2_ratio) {
    return Cue::depth_code(std::exp2(-2.f * log2_ratio));
}

// The cues: a body's light times C = 2^(k depth + size), all of it C times the body's wherever it
// is, its splat its size; nothing at k = 0 from the depth code; a disc's light; trail segments and
// world trails with the head's cued light and profile
void test_cues(HdrRenderer& renderer, sf::RenderTexture& window) {
    using namespace Constants::Graphics;
    renderer.set_groups(std::vector{group(sf::Color::White, 2.f)});
    HdrRenderer::Frame cued = frame(ColorMode::WHITE);
    cued.depth_cue = 2.f;
    // The size factor 16 at a pixel centre: one pixel, 16 times as bright
    renderer.draw(window, vertices({{.pos = {20.5f, 20.5f}, .size = Cue::size_code(4.f)}}),
            cued);
    CHECK(near(pixel(renderer, 20, 20), {16.f, 16.f, 16.f}, 1e-5f)
            && pixel(renderer, 21, 20) == sf::Vector3f() && pixel(renderer, 19, 20) == sf::Vector3f());
    // k = 0: the depth code does nothing, exactly
    HdrRenderer::Frame plain = cued;
    plain.depth_cue = 0.f;
    renderer.draw(window, vertices({{.pos = {20.5f, 20.5f}, .depth = nearer(3.f)}}),
            plain);
    CHECK(pixel(renderer, 20, 20) == sf::Vector3f(1.f, 1.f, 1.f));
    // The depth cue's light (2 and 2^1.5 times nearer than the target, 2^20 times: the floor's
    // 100^2 at k = 2, and 4 times farther), C times the body's wherever it is, exactly: the plain
    // tent's weights
    std::mt19937 random(9);
    std::uniform_real_distribution<float> offset(0.f, 1.f);
    float worst = 0.f;
    for (const float log2_ratio : {1.f, 1.5f, 20.f, -2.f}) {
        const float factor = std::exp2(2.f * std::min(log2_ratio, Cue::depth_log2_max()));
        for (int k = 0; k < 8; k++) {
            const sf::Vector2f pos(100.f + offset(random), 80.f + offset(random));
            renderer.draw(window, vertices({{.pos = pos, .depth = nearer(log2_ratio)}}),
                    cued);
            worst = std::max(worst,
                    std::abs(luminance_around(renderer, 100, 80, 4) / factor - 1.f));
        }
    }
    CHECK(worst < 1e-5f);
    // A ratio that isn't a power of 2, as Cue decodes it: 1.75 times nearer than the target
    const uint16_t between = Cue::depth_code(1.f / (1.75f * 1.75f));
    renderer.draw(window, vertices({{.pos = {100.5f, 80.5f}, .depth = between}}), cued);
    CHECK(std::abs(luminance_around(renderer, 100, 80, 4)
                          / std::exp2(Cue::log2_factor(between, Cue::SIZE_NEUTRAL, 2.f))
                  - 1.f)
                    < 2e-3f
            && std::abs(std::exp2(Cue::log2_factor(between, Cue::SIZE_NEUTRAL, 2.f))
                        / std::pow(1.75f, 2.f) - 1.f) < 3e-3f);
    // Near or far, a body's splat stays its size: at a pixel centre one pixel
    for (const float log2_ratio : {-2.f, 1.f, 20.f}) {
        renderer.draw(window, vertices({{.pos = {100.5f, 80.5f}, .depth = nearer(log2_ratio)}}),
                cued);
        const float light = std::exp2(2.f * std::min(log2_ratio, Cue::depth_log2_max()));
        CHECK(near(pixel(renderer, 100, 80), {light, light, light}, 1e-5f * light)
                && pixel(renderer, 101, 80) == sf::Vector3f()
                && pixel(renderer, 100, 81) == sf::Vector3f());
    }
    // A disc 5 px wide twice as near as the target: its light 4 times the plain disc's
    HdrRenderer::Frame discs = cued;
    discs.body_diameter_px = 5;
    renderer.draw(window, vertices({{.pos = {100.3f, 80.6f}}}), discs);
    const float plain_disc = luminance_around(renderer, 100, 80, 8);
    renderer.draw(window, vertices({{.pos = {100.3f, 80.6f}, .depth = nearer(1.f)}}),
            discs);
    CHECK(std::abs(luminance_around(renderer, 100, 80, 8) / (4.f * plain_disc) - 1.f) < 1e-5f);

    // A trail segment carries its head's cued light, as wide as its splat: through pixel centres
    // its light all along, nothing a row off
    HdrRenderer::Frame trails = cued;
    trails.trails_fade_s = 1.0;
    trails.frame_time_s = 0.0;
    trails.locked_white = 1.f;
    const uint16_t near_code = nearer(1.f);
    const float near_light = 4.f;
    renderer.reset_trails();
    renderer.draw(window, vertices({{.pos = {20.5f, 60.5f}, .depth = near_code}}), trails);
    renderer.draw(window, vertices({{.pos = {60.5f, 60.5f}, .depth = near_code}}), trails);
    bool along = true;
    for (uint32_t x = 24; x <= 56; x++) {
        along &= near(pixel(renderer, x, 60), {near_light, near_light, near_light}, 1e-4f)
                 && pixel(renderer, x, 61) == sf::Vector3f();
    }
    CHECK(along);
    // A world trail's line likewise: its light at the size factor 4, or twice as near, shown as
    // its age's share
    const sf::Color orange(0xff, 0xa0, 0x40);
    renderer.set_groups(std::vector{group(orange)});
    const sf::Vector3f unit_orange = Colors::unit_luminance(Colors::to_linear(orange));
    trails.locked_white = 8.f;
    trails.color_mode = ColorMode::GROUPS;
    sf::VertexArray lines(sf::PrimitiveType::Lines);
    append_world_line(lines, {20.5f, 100.5f}, {60.5f, 100.5f}, 0.5f, 0, false,
            Cue::DEPTH_NEUTRAL, Cue::size_code(2.f));
    append_world_line(lines, {20.5f, 120.5f}, {60.5f, 120.5f}, 0.5f, 0, false, near_code);
    renderer.reset_trails();
    renderer.draw(window, vertices({}), trails, lines);
    const auto shown = [&](sf::Vector3f light) {
        return ToneMath::trail_light(light, 0.5f, 1.f, 8.f,
                ToneMath::beta(ToneMath::softening(1.f), 8.f));
    };
    bool world = true;
    for (uint32_t x = 24; x <= 56; x++) {
        world &= near(world_pixel(renderer, x, 100), shown(4.f * unit_orange), 1e-4f)
                 && world_pixel(renderer, x, 101) == sf::Vector3f()
                 && near(world_pixel(renderer, x, 120), shown(near_light * unit_orange), 1e-4f)
                 && world_pixel(renderer, x, 121) == sf::Vector3f();
    }
    CHECK(world);
}

// Speed and Doppler colours match the CPU ramps; the density colormap spans inferno
void test_color_modes(HdrRenderer& renderer, sf::RenderTexture& window) {
    using namespace Constants::Graphics;
    renderer.set_groups(std::vector{group(sf::Color::White, 2.f)});
    HdrRenderer::Frame velocity = frame(ColorMode::SPEED);
    velocity.velocity_scale = 1000.f;
    std::vector<Body> bodies;
    const std::vector<float> ts = {0.f, 0.2f, 0.5f, 0.8f, 1.f, 1.7f};
    for (size_t k = 0; k < ts.size(); k++) {
        // Speed t * scale, whatever the line-of-sight velocity; and a line-of-sight velocity that
        // gives t in Doppler, whatever the speed
        bodies.push_back({.pos = {10.5f + 4 * k, 100.5f},
                .velocity = {1000.f * ts[k], 3000.f - 1500.f * k}});
        bodies.push_back({.pos = {10.5f + 4 * k, 110.5f},
                .velocity = {123.f + 4000.f * k, 2000.f * (ts[k] - 0.5f)}});
    }
    renderer.draw(window, vertices(bodies), velocity);
    bool speed = true;
    for (size_t k = 0; k < ts.size(); k++) {
        const sf::Vector3f ramp = Colors::unit_luminance(Colors::ramp_linear(SPEED_STOPS, ts[k]));
        speed &= near(pixel(renderer, 10 + 4 * k, 100), 2.f * ramp, 1e-4f);
    }
    CHECK(speed);
    velocity.color_mode = ColorMode::DOPPLER;
    renderer.draw(window, vertices(bodies), velocity);
    bool doppler = true;
    for (size_t k = 0; k < ts.size(); k++) {
        const sf::Vector3f ramp = Colors::unit_luminance(Colors::ramp_linear(DOPPLER_STOPS, ts[k]));
        doppler &= near(pixel(renderer, 10 + 4 * k, 110), 2.f * ramp, 1e-4f);
    }
    CHECK(doppler);
    // Receding (y > 0) is red, approaching blue
    const sf::Vector3f receding = pixel(renderer, 10 + 4 * 4, 110);
    const sf::Vector3f approaching = pixel(renderer, 10, 110);
    CHECK(receding.x > 3.f * receding.z && approaching.z > 3.f * approaching.x);

    // Density: inferno from just above black to white, every body alike
    HdrRenderer::Frame density = frame(ColorMode::DENSITY);
    density.locked_white = 160.f;
    std::vector<Body> stacked = stack(60, 30, 160);
    stacked.push_back({.pos = {50.5f + 0.995f, 30.5f}});  // a 0.005 weight on pixel (50, 30)
    window.clear(sf::Color::Black);
    renderer.draw(window, vertices(stacked), density);
    window.display();
    const sf::Image image = window.getTexture().copyToImage();
    const auto close = [](sf::Color a, sf::Color b) {
        return std::abs(a.r - b.r) <= 1 && std::abs(a.g - b.g) <= 1 && std::abs(a.b - b.b) <= 1;
    };
    CHECK(close(image.getPixel({50, 30}), DENSITY_STOPS[0]));
    CHECK(close(image.getPixel({60, 30}), DENSITY_STOPS[std::size(DENSITY_STOPS) - 1]));
    CHECK(image.getPixel({70, 30}) == sf::Color::Black);
}
}  // namespace


void Tests::light_shader(HdrRenderer& renderer, sf::RenderTexture& window) {
    RUN(test_deposits, renderer, window);
    RUN(test_cues, renderer, window);
    RUN(test_color_modes, renderer, window);
}
