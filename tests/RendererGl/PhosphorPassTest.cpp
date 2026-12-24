#include <algorithm>
#include <cmath>
#include <vector>

#include "Render/ToneMath.hpp"
#include "RendererGlTest.hpp"


namespace {
// A trail pixel of row 10 as the trail pass keeps it: alpha is the age, -1 - age for the selection
ToneMath::TrailPixel trail(HdrRenderer& renderer, uint32_t x) {
    const std::vector<float> rgba = renderer.read_image({{static_cast<int>(x), 10}, {1, 1}});
    const bool selected = rgba[3] < 0.f;
    return {{rgba[0], rgba[1], rgba[2]}, selected ? -1.f - rgba[3] : rgba[3], selected};
}

// The trails age and take new light as ToneMath models them, freeze while paused, are gone at the
// fade time however bright, and a reset clears them
void test_trails(HdrRenderer& renderer, sf::RenderTexture& window) {
    const float white = 40.f, beta = ToneMath::beta(ToneMath::softening(1.f), white);
    renderer.set_groups(std::vector{group(sf::Color(0xff, 0xa0, 0x40))});
    HdrRenderer::Frame trails = frame();
    trails.trails_fade_s = 2.0;
    trails.locked_white = white;
    // Pixels of 40 (at white), 20, 5 and 1 bodies, one that gets new light next frame, and a
    // selected body
    std::vector<Body> first;
    for (const auto [x, count] :
            {std::pair{10u, 40u}, {12u, 20u}, {14u, 5u}, {16u, 1u}, {18u, 3u}}) {
        const auto bodies = stack(x, 10, count);
        first.insert(first.end(), bodies.begin(), bodies.end());
    }
    first.push_back({.pos = {20.5f, 10.5f}, .highlight = true});
    renderer.reset_trails();
    renderer.draw(window, vertices(first), trails);
    std::vector<ToneMath::TrailPixel> before;
    for (uint32_t x = 10; x <= 20; x += 2) {
        before.push_back(trail(renderer, x));
    }
    CHECK(before[0].age == 0.f && !before[0].selected && before[5].selected);
    // A fifth of the fade time
    trails.frame_time_s = 0.4;
    renderer.draw(window, vertices(stack(18, 10, 30)), trails);
    bool matches = true;
    for (uint32_t k = 0; k < before.size(); k++) {
        const sf::Vector3f light = k == 4 ? 10.f * before[4].light : sf::Vector3f();
        const ToneMath::TrailPixel expected =
                ToneMath::trail_step(before[k], light, 0.f, 0.4f, 2.f, white, beta);
        const ToneMath::TrailPixel shown = trail(renderer, 10 + 2 * k);
        matches &= near(shown.light, expected.light, 1e-5f)
                   && std::abs(shown.age - expected.age) < 1e-6f
                   && shown.selected == expected.selected;
    }
    CHECK(matches && trail(renderer, 18).age == 0.f && trail(renderer, 10).age > 0.f);
    // Paused: frozen, exactly
    std::vector<float> frozen = renderer.read_image({{10, 10}, {11, 1}});
    trails.paused = true;
    for (int k = 0; k < 3; k++) {
        renderer.draw(window, vertices({}), trails);
    }
    CHECK(renderer.read_image({{10, 10}, {11, 1}}) == frozen);
    // At the fade time, black however bright; the newer light lasts its own fade time
    trails.paused = false;
    trails.frame_time_s = 1.6;
    renderer.draw(window, vertices({}), trails);
    CHECK(trail(renderer, 10) == ToneMath::TrailPixel{} && trail(renderer, 20).light == sf::Vector3f()
            && trail(renderer, 18).age > 0.f);
    trails.frame_time_s = 0.4;
    renderer.draw(window, vertices({}), trails);
    CHECK(trail(renderer, 18) == ToneMath::TrailPixel{});
    // Over half of a body of another colour takes a pixel its body outshines, the same colour
    // doesn't: a trail overlapping itself keeps its brightest light
    const sf::Color blue(0x40, 0x80, 0xff);
    renderer.set_groups(std::vector{group(sf::Color(0xff, 0xa0, 0x40)), group(blue)});
    trails.frame_time_s = 0.01;
    renderer.reset_trails();
    renderer.draw(window, vertices({{.pos = {40.5f, 10.5f}}, {.pos = {44.5f, 10.5f}}}), trails);
    const ToneMath::TrailPixel kept = trail(renderer, 44);
    renderer.draw(window, vertices({{.pos = {40.8f, 10.5f}, .group = 1}, {.pos = {44.8f, 10.5f}}}),
            trails);
    // Laid over the orange as far as it leaves it uncovered: a body's light all in all
    const ToneMath::TrailPixel taken = trail(renderer, 40);
    CHECK(taken.age == 0.f && taken.light.z > taken.light.x
            && std::abs(Colors::luminance(taken.light) - 1.f) < 0.01f);
    CHECK(trail(renderer, 44).light == kept.light && trail(renderer, 44).age > 0.f);
    // A reset clears everything
    renderer.draw(window, vertices(stack(30, 10, 40)), trails);
    renderer.reset_trails();
    trails.frame_time_s = 0.01;
    renderer.draw(window, vertices({}), trails);
    CHECK(pixel(renderer, 30, 10) == sf::Vector3f());
}

// A trail segment is the body swept from where it was: its profile across the line, as bright as
// the body all along and at its head (not twice), keeping the brightest light where segments
// cross; none on the first frame of trails, after a reset or while paused
void test_segments(HdrRenderer& renderer, sf::RenderTexture& window) {
    renderer.set_groups(std::vector{group(sf::Color::White)});
    HdrRenderer::Frame trails = frame(ColorMode::WHITE);
    trails.trails_fade_s = 1.0;
    trails.frame_time_s = 0.0;  // no fading
    trails.locked_white = 1.f;
    // Segments' ends go through clip space: their light is exact to about 1e-5
    const auto row = [&renderer](uint32_t x0, uint32_t x1, uint32_t y, float light) {
        bool all = true;
        for (uint32_t x = x0; x <= x1; x++) {
            const sf::Vector3f p = pixel(renderer, x, y);
            all &= std::max({std::abs(p.x - light), std::abs(p.y - light), std::abs(p.z - light)})
                   < 1e-4f;
        }
        return all;
    };
    const auto moved = [&](std::vector<Body> from, std::vector<Body> to) {
        renderer.reset_trails();
        renderer.draw(window, vertices(from), trails);
        renderer.draw(window, vertices(to), trails);
    };
    renderer.reset_trails();
    renderer.draw(window, vertices({{.pos = {20.5f, 60.5f}}}), trails);
    CHECK(std::abs(luminance_around(renderer, 40, 60, 25) - 1.f) < 1e-5f);  // the dot alone
    // Through pixel centres: 1 from end to end, its head included, and nothing beside
    renderer.draw(window, vertices({{.pos = {60.5f, 60.5f}}}), trails);
    CHECK(row(20, 60, 60, 1.f) && row(20, 60, 59, 0.f) && row(20, 60, 61, 0.f));
    // Between two rows: half the light in each, all along
    moved({{.pos = {20.5f, 100.f}}}, {{.pos = {60.5f, 100.f}}});
    CHECK(row(20, 60, 99, 0.5f) && row(20, 60, 100, 0.5f) && row(20, 60, 101, 0.f));
    // Bodies 5 px wide: a band 5 px wide, fully lit
    trails.body_diameter_px = 5;
    moved({{.pos = {20.5f, 140.5f}}}, {{.pos = {60.5f, 140.5f}}});
    bool band = row(22, 58, 137, 0.f) && row(22, 58, 143, 0.f);
    for (uint32_t y = 138; y <= 142; y++) {
        band &= row(20, 60, y, 1.f);
    }
    CHECK(band);
    // A body entering a crowd leaves its own light on its way, none of the crowd's
    std::vector<Body> crowd = stack(100, 140, 10);
    crowd.push_back({.pos = {60.5f, 140.5f}});
    std::vector<Body> entered = crowd;
    entered.back().pos = {100.5f, 140.5f};
    moved(crowd, entered);
    CHECK(row(60, 95, 140, 1.f) && near(pixel(renderer, 100, 140), {11.f, 11.f, 11.f}, 1e-5f));
    trails.body_diameter_px = 1;
    // Diagonal: the line's pixels as bright as the body, also where another segment crosses it;
    // a selected body's segment shows the selection
    moved({{.pos = {100.5f, 100.5f}}, {.pos = {120.5f, 100.5f}},
                  {.pos = {100.5f, 170.5f}, .highlight = true}},
            {{.pos = {140.5f, 140.5f}}, {.pos = {120.5f, 140.5f}},
                    {.pos = {140.5f, 170.5f}, .highlight = true}});
    bool diagonal = true;
    for (uint32_t k = 0; k <= 40; k++) {
        diagonal &= near(pixel(renderer, 100 + k, 100 + k), {1.f, 1.f, 1.f}, 1e-4f);
    }
    CHECK(diagonal && alpha(renderer, 120, 170) == -1.f && alpha(renderer, 110, 110) == 0.f);
    // Paused: no segment
    trails.paused = true;
    renderer.draw(window, vertices({{.pos = {60.5f, 180.5f}}}), trails);
    CHECK(pixel(renderer, 60, 150) == sf::Vector3f());
    // After a reset, the first frame has none either
    trails.paused = false;
    renderer.reset_trails();
    renderer.draw(window, vertices({{.pos = {60.5f, 60.5f}}}), trails);
    CHECK(pixel(renderer, 60, 120) == sf::Vector3f() && pixel(renderer, 40, 60) == sf::Vector3f());
}
}  // namespace


void Tests::phosphor_pass(HdrRenderer& renderer, sf::RenderTexture& window) {
    RUN(test_trails, renderer, window);
    RUN(test_segments, renderer, window);
}
