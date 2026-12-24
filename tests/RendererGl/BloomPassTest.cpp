#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "Constants/Constants.hpp"
#include "RendererGlTest.hpp"


namespace {
// Bloom: a bright pixel glows around itself, symmetrically and fading with distance, every level
// of the pyramid adding about the light above the threshold; twice that light glows twice as much;
// light under the threshold doesn't glow, and bloom leaves no trace once off
void test_bloom(HdrRenderer& renderer, sf::RenderTexture& window) {
    using namespace Constants::Graphics;
    renderer.set_groups(std::vector{group(sf::Color::White)});
    HdrRenderer::Frame bright_frame = frame(ColorMode::WHITE);
    bright_frame.locked_white = 2.f;
    bright_frame.bloom = true;
    const auto shot = [&](const std::vector<Body>& bodies, const HdrRenderer::Frame& f) {
        window.clear(sf::Color::Black);
        renderer.draw(window, vertices(bodies), f);
        window.display();
        return window.getTexture().copyToImage();
    };
    // 64 bodies at (128, 96): the 4x4 boxes holding them average 2x the white point. At half
    // size, the glow is centred between pixels 63 and 64, and rows 47 and 48.
    const sf::IntRect half({0, 0}, {static_cast<int>(SIZE.x / 2), static_cast<int>(SIZE.y / 2)});
    shot(stack(128, 96, 64), bright_frame);
    const std::vector<float> glow = renderer.read_bloom(half);
    const auto at = [&](const std::vector<float>& image, int x, int y) {
        return image[4 * ((48 + y) * half.size.x + (64 + x))];
    };
    bool symmetric = true, falling = true;
    for (int d = 0; d < 30; d++) {
        const float right = at(glow, d, 0), left = at(glow, -1 - d, 0);
        const float down = at(glow, 0, d), up = at(glow, 0, -1 - d);
        symmetric &= std::abs(right - left) <= 0.02f * right && std::abs(down - up) <= 0.02f * down
                     && std::abs(right - down) <= 0.02f * right;
        falling &= at(glow, d + 1, 0) < at(glow, d, 0);
    }
    CHECK(symmetric && falling && at(glow, 30, 0) > 0.f);
    float total = 0.f;  // in half-size pixels, each of 4 pixels
    for (size_t k = 0; k < glow.size(); k += 4) {
        total += Colors::luminance({glow[k], glow[k + 1], glow[k + 2]});
    }
    CHECK(std::abs(4.f * total / (BLOOM_LEVELS * 64.f) - 1.f) < 0.15f);
    shot(stack(128, 96, 128), bright_frame);
    const std::vector<float> brighter = renderer.read_bloom(half);
    CHECK(std::abs(at(brighter, 5, 3) / at(glow, 5, 3) - 2.f) < 1e-3f);
    // A pixel thousands of times the white point glows no more than BLOOM_CAP of it: 2^12 and
    // 2^20 times a body's light, their 4x4 boxes 128 and 2^15 times the white point
    shot({{.pos = {128.5f, 96.5f}, .size = Cue::size_code(12.f)}}, bright_frame);
    const std::vector<float> capped = renderer.read_bloom(half);
    shot({{.pos = {128.5f, 96.5f}, .size = Cue::size_code(20.f)}}, bright_frame);
    const std::vector<float> star = renderer.read_bloom(half);
    CHECK(at(capped, 5, 3) > 0.f && std::abs(at(star, 5, 3) / at(capped, 5, 3) - 1.f) < 1e-4f);
    // A body glows the same wherever it is on the pixels: just over the threshold (its 4x4 box
    // twice the white point), and 2^12 and 2^20 times a body's light, far above the cap, where
    // each box weighted by its own light took the cap in four boxes or in nine
    for (const float size : {6.f, 12.f, 20.f}) {
        float lowest = std::numeric_limits<float>::infinity(), highest = 0.f;
        for (const sf::Vector2f offset : {sf::Vector2f(0.f, 0.f), sf::Vector2f(0.25f, 0.6f),
                     sf::Vector2f(0.5f, 0.5f), sf::Vector2f(1.f, 0.3f), sf::Vector2f(1.37f, 1.81f),
                     sf::Vector2f(2.f, 1.f)}) {
            shot({{.pos = sf::Vector2f(128.5f, 96.5f) + offset, .size = Cue::size_code(size)}},
                    bright_frame);
            const std::vector<float> moved = renderer.read_bloom(half);
            float sum = 0.f;
            for (size_t k = 0; k < moved.size(); k += 4) {
                sum += Colors::luminance({moved[k], moved[k + 1], moved[k + 2]});
            }
            lowest = std::min(lowest, sum);
            highest = std::max(highest, sum);
        }
        CHECK(lowest > 0.f && highest / lowest < 1.002f);
    }
    // Light under the threshold: no glow at all
    const std::vector<Body> dim = stack(100, 50, 2);
    shot(dim, bright_frame);
    const std::vector<float> none = renderer.read_bloom(half);
    CHECK(std::all_of(none.begin(), none.end(), [](float v) { return v == 0.f; }));
    // Without bloom, the same frame of the dither (1024 frames on) after bloom ran is the same
    HdrRenderer::Frame plain = bright_frame;
    plain.bloom = false;
    const sf::Image before = shot(dim, plain);
    for (int k = 0; k < 1023; k++) {
        renderer.draw(window, vertices(stack(128, 96, 64)), bright_frame);
    }
    const sf::Image after = shot(dim, plain);
    CHECK(std::equal(before.getPixelsPtr(), before.getPixelsPtr() + 4 * SIZE.x * SIZE.y,
            after.getPixelsPtr()));
}
}  // namespace


void Tests::bloom_pass(HdrRenderer& renderer, sf::RenderTexture& window) {
    RUN(test_bloom, renderer, window);
}
