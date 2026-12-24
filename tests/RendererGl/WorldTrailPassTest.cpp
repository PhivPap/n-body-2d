#include <algorithm>
#include <cmath>
#include <vector>

#include "Constants/Constants.hpp"
#include "Render/ToneMath.hpp"
#include "RendererGlTest.hpp"


namespace {
// World trails: a line is its body's profile across it, shown at its age's share of its level as
// ToneMath has it, alpha the selection's share; where lines cross, the newest that half covers a
// pixel is on top, and a line drawn over itself keeps the newer light; its older end is rounded;
// the phosphor goes on as before; the tonemap shows the lines at their shares, the brighter of
// them and the phosphor's; without trails, there are none
void test_world_trails(HdrRenderer& renderer, sf::RenderTexture& window) {
    using namespace Constants::Graphics;
    const float white = 4.f, beta = ToneMath::beta(ToneMath::softening(1.f), white), fade = 2.f;
    const sf::Color orange(0xff, 0xa0, 0x40), blue(0x40, 0x80, 0xff);
    renderer.set_groups(std::vector{group(orange), group(blue, 2.f)});
    const sf::Vector3f unit_orange = Colors::unit_luminance(Colors::to_linear(orange));
    const sf::Vector3f unit_blue = Colors::unit_luminance(Colors::to_linear(blue));
    HdrRenderer::Frame trails = frame();
    trails.trails_fade_s = fade;
    trails.frame_time_s = 0.0;
    trails.locked_white = white;
    const auto shown = [&](sf::Vector3f light, float age) {
        return ToneMath::trail_light(light, age, fade, white, beta);
    };
    // Through pixel centres, and between two rows: the profile at the line's share, from its
    // older end on (its newer end is the next line's, or its body's)
    sf::VertexArray lines(sf::PrimitiveType::Lines);
    append_world_line(lines, {20.5f, 20.5f}, {60.5f, 20.5f}, 0.5f);
    append_world_line(lines, {20.5f, 40.f}, {60.5f, 40.f}, 1.5f, 1);
    renderer.reset_trails();
    renderer.draw(window, vertices({}), trails, lines);
    bool profile = true;
    for (uint32_t x = 20; x < 60; x++) {
        profile &= near(world_pixel(renderer, x, 20), shown(unit_orange, 0.5f), 1e-4f)
                   && world_pixel(renderer, x, 19) == sf::Vector3f()
                   && world_pixel(renderer, x, 21) == sf::Vector3f()
                   && near(world_pixel(renderer, x, 39), shown(unit_blue, 1.5f), 1e-4f)
                   && near(world_pixel(renderer, x, 40), shown(unit_blue, 1.5f), 1e-4f)
                   && world_alpha(renderer, x, 20) == 0.f;
    }
    CHECK(profile);
    CHECK(pixel(renderer, 40, 20) == sf::Vector3f());  // the phosphor holds none of it

    // Crossing: the newer on top where it half covers a pixel, whatever the older's brightness,
    // and where it covers less, the brighter of each channel (no dark outline); a line drawn again
    // over itself: the newer light, not added up
    lines.clear();
    append_world_line(lines, {80.5f, 60.5f}, {120.5f, 60.5f}, 0.2f);  // newest first
    append_world_line(lines, {180.5f, 60.2f}, {220.5f, 60.2f}, 0.2f);
    append_world_line(lines, {100.5f, 40.5f}, {100.5f, 80.5f}, 1.0f, 1);
    append_world_line(lines, {200.5f, 40.5f}, {200.5f, 80.5f}, 1.0f, 1);
    append_world_line(lines, {140.5f, 40.5f}, {140.5f, 80.5f}, 0.2f, 1);
    append_world_line(lines, {120.5f, 60.5f}, {160.5f, 60.5f}, 1.0f);
    append_world_line(lines, {20.5f, 100.5f}, {60.5f, 100.5f}, 0.3f);
    append_world_line(lines, {20.5f, 100.5f}, {60.5f, 100.5f}, 1.2f);
    renderer.draw(window, vertices({}), trails, lines);
    CHECK(near(world_pixel(renderer, 100, 60), shown(unit_orange, 0.2f), 1e-4f));
    CHECK(near(world_pixel(renderer, 100, 50), shown(2.f * unit_blue, 1.0f), 1e-4f));
    CHECK(near(world_pixel(renderer, 140, 60), shown(2.f * unit_blue, 0.2f), 1e-4f));
    CHECK(near(world_pixel(renderer, 150, 60), shown(unit_orange, 1.0f), 1e-4f));
    CHECK(near(world_pixel(renderer, 40, 100), shown(unit_orange, 0.3f), 1e-4f));
    const sf::Vector3f edge = shown(0.3f * unit_orange, 0.2f), under = shown(2.f * unit_blue, 1.f);
    CHECK(near(world_pixel(renderer, 200, 60), shown(0.7f * unit_orange, 0.2f), 1e-4f)
            && near(world_pixel(renderer, 200, 59),
                    {std::max(edge.x, under.x), std::max(edge.y, under.y),
                            std::max(edge.z, under.z)},
                    1e-4f));
    // Also on the first frame after a resize, which makes the targets anew
    renderer.resize(SIZE);
    renderer.draw(window, vertices({}), trails, lines);
    CHECK(near(world_pixel(renderer, 100, 60), shown(unit_orange, 0.2f), 1e-4f));

    // A wider line, 5 px: its older end rounded as far as its light reaches (no splat there), fully
    // lit 2 px before it, not 3 px before; as wide and as bright as it says, whatever the splats'
    // size
    lines.clear();
    append_world_line(lines, {40.5f, 140.5f}, {80.5f, 140.5f}, 0.0f, 0, false, Cue::DEPTH_NEUTRAL,
            Cue::SIZE_NEUTRAL, 2.5f);
    append_world_line(lines, {140.5f, 140.5f}, {180.5f, 140.5f}, 0.5f, 0, false, Cue::DEPTH_NEUTRAL,
            Cue::SIZE_NEUTRAL, 2.8f, 0.125f);
    HdrRenderer::Frame big = trails;
    big.body_diameter_px = 9;
    renderer.draw(window, vertices({}), big, lines);
    CHECK(near(world_pixel(renderer, 38, 140), shown(unit_orange, 0.f), 1e-4f)
            && world_pixel(renderer, 37, 140) == sf::Vector3f()
            && near(world_pixel(renderer, 39, 142),
                    shown((3.f - std::sqrt(5.f)) * unit_orange, 0.f), 1e-4f));
    CHECK(near(world_pixel(renderer, 160, 140), shown(0.125f * unit_orange, 0.5f), 1e-4f)
            && near(world_pixel(renderer, 160, 142), shown(0.125f * unit_orange, 0.5f), 1e-4f)
            && near(world_pixel(renderer, 160, 143), shown(0.0375f * unit_orange, 0.5f), 1e-4f)
            && world_pixel(renderer, 160, 144) == sf::Vector3f());

    // The phosphor as before: a body's light at a world line's pixel, the brighter shown
    lines.clear();
    append_world_line(lines, {20.5f, 160.5f}, {60.5f, 160.5f}, 1.8f);
    renderer.reset_trails();
    window.clear(sf::Color::Black);
    renderer.draw(window, vertices({{.pos = {40.5f, 160.5f}}, {.pos = {40.5f, 170.5f}}}), trails,
            lines);
    window.display();
    CHECK(near(pixel(renderer, 40, 160), unit_orange, 1e-5f)
            && near(pixel(renderer, 40, 170), unit_orange, 1e-5f)
            && pixel(renderer, 30, 160) == sf::Vector3f()
            && near(world_pixel(renderer, 30, 160), shown(unit_orange, 1.8f), 1e-4f));
    sf::Image image = window.getTexture().copyToImage();
    CHECK(std::abs(image.getPixel({40, 160}).r - image.getPixel({40, 170}).r) <= 2
            && image.getPixel({30, 160}).r < image.getPixel({40, 160}).r / 4);
    // In Doppler, the age in x (the velocity along the line of sight in y)
    HdrRenderer::Frame doppler = trails;
    doppler.color_mode = ColorMode::DOPPLER;
    lines.clear();
    append_world_line(lines, {20.5f, 180.5f}, {60.5f, 180.5f}, 0.f);
    lines[1].texCoords = {1.5f, 0.f};
    renderer.draw(window, vertices({}), doppler, lines);
    const sf::Vector3f grey =
            Colors::unit_luminance(Colors::ramp_linear(DOPPLER_STOPS, 0.5f));
    CHECK(near(world_pixel(renderer, 40, 180), shown(grey, 1.5f), 1e-4f));

    // Shown at its age's share of its level, the selection's in its colour; without trails, none
    trails.locked_white = 1.f;
    lines.clear();
    append_world_line(lines, {20.5f, 120.5f}, {60.5f, 120.5f}, 1.0f);
    append_world_line(lines, {20.5f, 130.5f}, {60.5f, 130.5f}, 1.0f, 0, true);
    renderer.reset_trails();
    window.clear(sf::Color::Black);
    renderer.draw(window, vertices({}), trails, lines);
    window.display();
    image = window.getTexture().copyToImage();
    const sf::Color half = image.getPixel({40, 120}), selected = image.getPixel({40, 130});
    CHECK(std::abs(half.r - 128) <= 2 && std::abs(selected.r - 128) <= 2 && selected.g <= 1
            && image.getPixel({40, 125}) == sf::Color::Black);
    CHECK(world_alpha(renderer, 40, 130) == 0.5f && world_alpha(renderer, 40, 120) == 0.f);
    HdrRenderer::Frame off = trails;
    off.trails_fade_s = 0.0;
    window.clear(sf::Color::Black);
    renderer.draw(window, vertices({}), off, lines);
    window.display();
    image = window.getTexture().copyToImage();
    CHECK(image.getPixel({40, 120}) == sf::Color::Black);
}

// The world trails of bodies with a radius, whose lines say how bright they show: that share of
// their colour's full brightness, fading with their age, whatever the white point is, what light
// their group gives and how the splats are, with that share of its light where they cover a pixel
// partly; each over the lines after it, though they are newer, and with the others' the brighter of
// each channel
void test_full_world_trails(HdrRenderer& renderer, sf::RenderTexture& window) {
    const sf::Color orange(0xff, 0xa0, 0x40), blue(0x40, 0x80, 0xff);
    renderer.set_groups(std::vector{group(orange, 1e-6f), group(blue, 100.f)});
    HdrRenderer::Frame trails = frame();
    trails.trails_fade_s = 2.0;
    trails.frame_time_s = 0.0;
    const auto encoded = [](float light) { return 1.055f * std::pow(light, 1.f / 2.4f) - 0.055f; };
    const auto line = [](sf::VertexArray& lines, sf::Vector2f from, sf::Vector2f to, float age_s,
                              uint8_t group, float share, float half_width = 0.5f) {
        append_world_line(lines, from, to, age_s, group, false, Cue::DEPTH_NEUTRAL,
                Cue::SIZE_NEUTRAL, half_width, -share);
    };
    for (const float white : {1e-9f, 4.f, 1e9f}) {
        trails.locked_white = white;
        sf::VertexArray lines(sf::PrimitiveType::Lines);
        // One that stands in for a particle's, in the brightness of its light: at the white point
        append_world_line(lines, {140.5f, 40.5f}, {140.5f, 80.5f}, 0.f, 1, false,
                Cue::DEPTH_NEUTRAL, Cue::SIZE_NEUTRAL, 0.5f, white / 100.f);
        line(lines, {20.5f, 20.5f}, {60.5f, 20.5f}, 0.f, 0, 1.f);
        line(lines, {20.5f, 30.5f}, {60.5f, 30.5f}, 1.f, 0, 1.f);
        line(lines, {20.5f, 40.5f}, {60.5f, 40.5f}, 1.f, 0, 0.6f);
        line(lines, {20.5f, 50.f}, {60.5f, 50.f}, 0.f, 1, 1.f);
        line(lines, {20.5f, 70.5f}, {60.5f, 70.5f}, 0.f, 1, 1.f, 2.8f);
        line(lines, {80.5f, 60.5f}, {160.5f, 60.5f}, 1.f, 0, 1.f);
        line(lines, {100.5f, 40.5f}, {100.5f, 80.5f}, 0.f, 1, 1.f);
        line(lines, {130.5f, 50.5f}, {150.5f, 50.5f}, 0.f, 0, 1.f);
        renderer.reset_trails();
        window.clear(sf::Color::Black);
        renderer.draw(window, vertices({}), trails, lines);
        window.display();
        const sf::Image image = window.getTexture().copyToImage();
        const auto shows = [&](uint32_t x, uint32_t y, sf::Color color, float share) {
            const sf::Color c = image.getPixel({x, y});
            return std::abs(c.r - share * color.r) <= 2.f && std::abs(c.g - share * color.g) <= 2.f
                   && std::abs(c.b - share * color.b) <= 2.f;
        };
        CHECK(shows(40, 20, orange, 1.f) && shows(40, 30, orange, 0.5f)
                && shows(40, 40, orange, 0.3f) && shows(40, 21, sf::Color::Black, 1.f));
        CHECK(shows(40, 49, blue, encoded(0.5f)) && shows(40, 50, blue, encoded(0.5f)));
        CHECK(shows(40, 70, blue, 1.f) && shows(40, 72, blue, 1.f)
                && shows(40, 73, blue, encoded(0.3f))
                && shows(40, 74, sf::Color::Black, 1.f));
        CHECK(shows(90, 60, orange, 0.5f) && shows(100, 50, blue, 1.f)
                && shows(100, 60, orange, 0.5f));
        const sf::Vector3f both = world_pixel(renderer, 140, 50);
        const sf::Vector3f its = world_pixel(renderer, 145, 50);
        const sf::Vector3f particle = world_pixel(renderer, 140, 70);
        CHECK(shows(140, 70, blue, 1.f) && its.x > particle.x && its.z < particle.z
                && near(both, {std::max(its.x, particle.x), std::max(its.y, particle.y),
                                      std::max(its.z, particle.z)}, 1e-4f));
    }
}
}  // namespace


void Tests::world_trail_pass(HdrRenderer& renderer, sf::RenderTexture& window) {
    RUN(test_world_trails, renderer, window);
    RUN(test_full_world_trails, renderer, window);
}
