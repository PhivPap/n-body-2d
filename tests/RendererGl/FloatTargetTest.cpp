#include <algorithm>
#include <vector>

#include "Render/FloatTarget.hpp"
#include "RendererGlTest.hpp"


namespace {
void test_float_targets(HdrRenderer& renderer, sf::RenderTexture& window) {
    sf::RenderTexture target;
    resize_float_target(target, {4, 4});
    const std::vector<float> zero = read_pixels(target, {{0, 0}, {4, 4}});
    CHECK(std::all_of(zero.begin(), zero.end(), [](float v) { return v == 0.f; }));
    // 5000 bodies add up exactly: no 8-bit or half-float rounding
    renderer.set_groups(std::vector{group(sf::Color::White)});
    renderer.draw(window, vertices(stack(10, 20, 5000)), frame(ColorMode::WHITE));
    CHECK(pixel(renderer, 10, 20) == sf::Vector3f(5000.f, 5000.f, 5000.f));
    CHECK(pixel(renderer, 11, 20) == sf::Vector3f());
}
}  // namespace


void Tests::float_target(HdrRenderer& renderer, sf::RenderTexture& window) {
    RUN(test_float_targets, renderer, window);
}
