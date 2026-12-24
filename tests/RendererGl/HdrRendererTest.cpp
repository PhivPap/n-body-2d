#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "Render/ToneMath.hpp"
#include "RendererGlTest.hpp"


namespace {
// The bodies with a radius and the trails: the phosphor keeps none of their light, as discs or as
// points, so that nothing of them stays where they were; the window shows them with the trails,
// their light added to that of the particles' trails before them, as the particles' own is, and
// their world trails with both, the brighter of each; and before anything has moved, the frame is
// what it is without trails, its exposure and its bloom too
void test_sized_with_trails(HdrRenderer& renderer, sf::RenderTexture& window) {
    const float white = 8.f, beta = ToneMath::beta(ToneMath::softening(1.f), white), fade = 1.f;
    renderer.set_groups(std::vector{group(sf::Color::White)});
    HdrRenderer::Frame trails = frame(ColorMode::WHITE);
    trails.trails_fade_s = fade;
    trails.frame_time_s = 0.0;
    trails.locked_white = white;
    const Projection perspective = disc_projection();
    const Cue::Depth depth = Cue::depth(10.0, true);
    sf::Image image;
    const auto draw = [&](const DiscScene& scene, const sf::VertexArray& lines = {}) {
        window.clear(sf::Color::Black);
        renderer.draw(window, vertices(scene.bodies), trails, lines, scene.batch);
        window.display();
        image = window.getTexture().copyToImage();
    };
    const auto shows = [&](uint32_t x, uint32_t y, float light) {
        const float level = std::min(ToneMath::level(light, white, beta), 1.f);
        return std::abs(image.getPixel({x, y}).r - 255.f * level) <= 2.f;
    };
    // A disc of 10 px in radius, 2^8 of a body's light over its area, and a point beside it
    const auto place = [&](double x_m) {
        DiscScene scene;
        scene.add(perspective, depth, {x_m, 0.0, 10.0}, 1.0, 0, false, Cue::size_code(8.f));
        scene.batch.points.append(vertices({{.pos = {static_cast<float>(128.0 + 10.0 * x_m) + 0.5f,
                                                      150.5f}, .size = Cue::size_code(2.f)}})[0]);
        return scene;
    };
    const DiscScene here = place(0.0);
    const float disc_px = 256.f * static_cast<float>(here.discs[0].light_per_px);
    renderer.reset_trails();
    draw(here);
    CHECK(disc_px > 0.7f && disc_px < 0.9f && shows(128, 96, disc_px) && shows(128, 150, 4.f));
    CHECK(pixel(renderer, 128, 96) == sf::Vector3f()
            && pixel(renderer, 128, 150) == sf::Vector3f());
    // Moved away: nothing where they were, though nothing fades
    const DiscScene away = place(5.0);
    draw(away);
    CHECK(shows(178, 96, 256.f * static_cast<float>(away.discs[0].light_per_px))
            && shows(178, 150, 4.f)
            && image.getPixel({128, 96}) == sf::Color::Black
            && image.getPixel({128, 150}) == sf::Color::Black
            && image.getPixel({150, 150}) == sf::Color::Black);
    // A particle crossing before the disc: its trail over it adds to its light, as it is and half
    // way through its fade
    DiscScene crossing = here;
    crossing.bodies.push_back({.pos = {100.5f, 96.5f}, .depth = depth.code({0.0, 0.0, 5.0})});
    renderer.reset_trails();
    draw(crossing);
    crossing.bodies.back().pos = {156.5f, 96.5f};
    draw(crossing);
    CHECK(shows(110, 96, 1.f) && shows(125, 96, disc_px + 1.f) && shows(125, 90, disc_px));
    trails.frame_time_s = 0.5;
    draw(here);
    const float faded = ToneMath::trail_light({1.f, 1.f, 1.f}, 0.5f, fade, white, beta).x;
    CHECK(faded > 0.2f && faded < 0.6f && shows(110, 96, faded) && shows(125, 96, disc_px + faded));
    // Their world trails: a line at 0.6 of full brightness beside the disc, and before it, where
    // the brighter shows; behind it none
    trails.frame_time_s = 0.0;
    for (const double distance : {5.0, 20.0}) {
        sf::VertexArray lines(sf::PrimitiveType::Lines);
        append_world_line(lines, {100.5f, 96.5f}, {156.5f, 96.5f}, 0.f, 0, false,
                depth.code({0.0, 0.0, distance}, 0.0), Cue::SIZE_NEUTRAL, 2.f, -0.6f);
        renderer.reset_trails();
        draw(here, lines);
        const auto red = [&image](uint32_t x, uint32_t y) { return image.getPixel({x, y}).r; };
        CHECK(std::abs(red(110, 96) - 153) <= 2 && std::abs(red(110, 98) - 113) <= 2
                && shows(128, 100, disc_px)
                && (distance < 10.0 ? std::abs(red(128, 96) - 153) <= 2 : shows(128, 96, disc_px)));
    }
    // All of their light is metered and glows, once, and turns white near the white point as
    // without trails: a disc partly before another, one selected, and points beside them, before
    // one and behind it
    const auto point = [&](sf::Vector2f pos, double distance, float size_log2 = 0.f) {
        return Body{.pos = pos, .depth = depth.code({0.0, 0.0, distance}),
                .size = Cue::size_code(size_log2)};
    };
    DiscScene crowd;
    crowd.add(perspective, depth, {0.0, 0.0, 10.0}, 1.0, 0, false, Cue::size_code(12.f));
    crowd.add(perspective, depth, {0.9, 0.0, 8.0}, 0.5, 0, false, Cue::size_code(9.f));
    crowd.add(perspective, depth, {-4.0, 1.0, 10.0}, 0.6, 0, true, Cue::size_code(10.f));
    crowd.bodies.push_back(point({200.5f, 40.5f}, 10.0, 4.f));
    crowd.batch.points = vertices({point({124.5f, 96.5f}, 5.0), point({124.5f, 92.5f}, 20.0),
            point({60.5f, 150.5f}, 10.0, 3.f)});
    renderer.set_groups(std::vector{group(sf::Color(255, 120, 40))});
    trails.color_mode = ColorMode::GROUPS;
    trails.locked_white.reset();
    trails.exposure_ev = 2.0;  // the white point is the light of the brightest: nothing would glow
    trails.bloom = true;
    const sf::IntRect half({0, 0}, {static_cast<int>(SIZE.x / 2), static_cast<int>(SIZE.y / 2)});
    std::array<sf::Image, 2> images;
    std::array<std::vector<float>, 2> glows;
    std::array<float, 2> whites{};
    for (size_t k = 0; k < 2; k++) {
        trails.trails_fade_s = k ? fade : 0.0;
        renderer.resize(SIZE);  // the exposure snaps
        draw(crowd);
        images[k] = image;
        glows[k] = renderer.read_bloom(half);
        whites[k] = renderer.read_white_point();
    }
    int image_error = 0;
    for (uint32_t i = 0; i < SIZE.x * SIZE.y; i++) {
        const sf::Color a = images[0].getPixel({i % SIZE.x, i / SIZE.x});
        const sf::Color b = images[1].getPixel({i % SIZE.x, i / SIZE.x});
        image_error = std::max({image_error, std::abs(a.r - b.r), std::abs(a.g - b.g),
                std::abs(a.b - b.b)});
    }
    float glow_error = 0.f;
    for (size_t k = 0; k < glows[0].size(); k++) {
        glow_error = std::max(glow_error, std::abs(glows[0][k] - glows[1][k]));
    }
    CHECK(whites[0] > 2.f && std::abs(whites[1] / whites[0] - 1.f) < 1e-3f);
    CHECK(glows[0][4 * (48 * half.size.x + 64)] > 0.01f && glow_error < 1e-4f);
    CHECK(image_error <= 2);
}
}  // namespace


void Tests::hdr_renderer(HdrRenderer& renderer, sf::RenderTexture& window) {
    RUN(test_sized_with_trails, renderer, window);
}
