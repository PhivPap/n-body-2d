#include <cmath>
#include <vector>

#include "Constants/Constants.hpp"
#include "Render/ToneMath.hpp"
#include "RendererGlTest.hpp"


namespace {
void test_tonemap(HdrRenderer& renderer, sf::RenderTexture& window) {
    sf::Image image;
    const auto shown = [&image](uint32_t x, uint32_t y) { return image.getPixel({x, y}); };
    renderer.set_groups(std::vector{group(sf::Color::White), group(sf::Color::Red)});
    HdrRenderer::Frame locked = frame();
    locked.locked_white = 16.f;
    std::vector<Body> bodies;
    for (const auto [x, count] :
            {std::pair{20u, 1u}, {22u, 2u}, {24u, 4u}, {26u, 8u}, {28u, 16u}}) {
        const auto stacked = stack(x, 30, count);
        bodies.insert(bodies.end(), stacked.begin(), stacked.end());
    }
    const auto red = stack(40, 30, 1, 1);  // below the whitening
    bodies.insert(bodies.end(), red.begin(), red.end());
    window.clear(sf::Color::Black);
    renderer.draw(window, vertices(bodies), locked);
    window.display();
    image = window.getTexture().copyToImage();
    CHECK(shown(21, 30) == sf::Color::Black && shown(5, 5) == sf::Color::Black);  // no dither
    CHECK(shown(28, 30).r >= 254 && shown(28, 30).g >= 254 && shown(28, 30).b >= 254);
    bool monotonic = true;
    for (uint32_t x = 20; x < 28; x += 2) {
        monotonic &= shown(x + 2, 30).r > shown(x, 30).r + 2;
    }
    CHECK(monotonic && shown(20, 30).r > 10);
    const sf::Color pure_red = shown(40, 30);
    CHECK(pure_red.r > 100 && pure_red.g <= 1 && pure_red.b <= 1);
    // EV: +1 halves the white point
    HdrRenderer::Frame brighter = locked;
    brighter.exposure_ev = 1.0;
    window.clear(sf::Color::Black);
    renderer.draw(window, vertices(stack(28, 30, 8)), brighter);
    window.display();
    image = window.getTexture().copyToImage();
    CHECK(shown(28, 30).r >= 254);
    // A stretch of 16: a single body lifted from 44 to over 120, the white point still white
    HdrRenderer::Frame stretched = locked;
    stretched.stretch = 16.f;
    window.clear(sf::Color::Black);
    renderer.draw(window, vertices(bodies), stretched);
    window.display();
    image = window.getTexture().copyToImage();
    CHECK(shown(20, 30).r > 120 && shown(28, 30).r >= 254);
    // Over the grid's grey: light as bright as it hides it, fainter light doesn't darken it (a
    // single body at a white point of 256 is shown at 22/255), and unlit pixels leave it
    const uint8_t grid = Constants::Graphics::GRID_COLOR.a;
    const sf::Color grey(grid, grid, grid);
    window.clear(grey);
    renderer.draw(window, vertices(bodies), locked);
    window.display();
    image = window.getTexture().copyToImage();
    CHECK(shown(5, 5) == grey);
    CHECK(shown(28, 30).r >= 254 && shown(40, 30).r > 100 && shown(40, 30).g <= 1);
    HdrRenderer::Frame dim = locked;
    dim.locked_white = 256.f;
    window.clear(grey);
    renderer.draw(window, vertices(bodies), dim);
    window.display();
    image = window.getTexture().copyToImage();
    CHECK(255.f * ToneMath::level(1.f, 256.f, ToneMath::beta(ToneMath::softening(1.f), 256.f))
                    < grid
            && std::abs(shown(20, 30).r - grid) <= 1);
    // Trails half way through their fade: at half their level, the selection's at half its colour
    HdrRenderer::Frame trails = locked;
    trails.trails_fade_s = 2.0;
    std::vector<Body> lit = stack(28, 30, 16);
    lit.push_back({.pos = {50.5f, 30.5f}, .highlight = true});
    renderer.reset_trails();
    renderer.draw(window, vertices(lit), trails);
    trails.frame_time_s = 1.0;
    window.clear(sf::Color::Black);
    renderer.draw(window, vertices({}), trails);
    window.display();
    image = window.getTexture().copyToImage();
    CHECK(std::abs(shown(28, 30).r - 128) <= 2 && std::abs(shown(50, 30).r - 128) <= 2
            && shown(50, 30).g <= 1);
    // At the white point a body turns white, but its trail keeps its hue, the phosphor's and the
    // world's
    trails.frame_time_s = 0.0;
    renderer.reset_trails();
    Body moving{.pos = {60.5f, 60.5f}, .group = 1, .size = Cue::size_code(4.f)};
    renderer.draw(window, vertices({moving}), trails);
    moving.pos.x = 90.5f;
    sf::VertexArray line(sf::PrimitiveType::Lines);
    append_world_line(line, {60.5f, 80.5f}, {90.5f, 80.5f}, 0.f, 1, false, Cue::DEPTH_NEUTRAL,
            Cue::SIZE_NEUTRAL, 0.5f, 16.f);
    window.clear(sf::Color::Black);
    renderer.draw(window, vertices({moving}), trails, line);
    window.display();
    image = window.getTexture().copyToImage();
    CHECK(shown(90, 60).r >= 254 && shown(90, 60).g >= 254);
    for (const uint32_t y : {60u, 80u}) {
        CHECK(shown(75, y).r >= 254 && shown(75, y).g <= 1 && shown(75, y).b <= 1);
    }
    // Selected bodies: the selection colour at full brightness in every mode, from a quarter of a
    // pixel (a body on the corner of four)
    const std::vector<Body> selected = {{.pos = {50.5f, 30.5f}, .highlight = true},
            {.pos = {60.f, 30.f}, .highlight = true}};
    for (const ColorMode mode : {ColorMode::GROUPS, ColorMode::DENSITY}) {
        HdrRenderer::Frame f = locked;
        f.color_mode = mode;
        window.clear(sf::Color::Black);
        renderer.draw(window, vertices(selected), f);
        window.display();
        image = window.getTexture().copyToImage();
        using Constants::Graphics::SELECT_COLOR;
        CHECK(shown(50, 30) == SELECT_COLOR && shown(59, 29) == SELECT_COLOR
                && shown(60, 30) == SELECT_COLOR && shown(52, 30) == sf::Color::Black);
    }
}
}  // namespace


void Tests::tonemap_pass(HdrRenderer& renderer, sf::RenderTexture& window) {
    RUN(test_tonemap, renderer, window);
}
