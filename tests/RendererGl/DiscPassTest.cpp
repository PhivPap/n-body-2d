#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <vector>

#include "Constants/Constants.hpp"
#include "Render/Lighting.hpp"
#include "Render/Shadow.hpp"
#include "RendererGlTest.hpp"


namespace {
// Bodies at their real size: a disc's size, light and depths; its silhouette as Disc::hit() has it
// off the axis; bodies behind it hidden, in front added; a dark one's no light; discs hiding each
// other; orthographic; the selection's rim; trail segments and world trails behind it hidden, in
// front shown; its hue kept at the white point; the exposure following a dim one down
void test_discs(HdrRenderer& renderer, sf::RenderTexture& window) {
    using namespace Constants::Graphics;
    using Kind = Projection::Kind;
    using Vec = Projection::Vec;
    const sf::Color orange(0xff, 0xa0, 0x40);
    const sf::Vector3f unit_orange = Colors::unit_luminance(Colors::to_linear(orange));
    renderer.set_groups(std::vector{group(sf::Color::White), group(orange)});
    const Projection perspective = disc_projection();
    const Cue::Depth depth = Cue::depth(10.0, true);
    HdrRenderer::Frame plain = frame(ColorMode::WHITE);
    plain.locked_white = 1.f;
    static const sf::VertexArray no_lines;
    // A body 10 m away on the axis with a radius of 1 m: a disc of f tan(alpha) = 10.05 px, its
    // light 1 spread over its solid angle in central pixels (1.008 of it on screen: tan against
    // sin), anti-aliased along its edge
    DiscScene one;
    one.add(perspective, depth, {0.0, 0.0, 10.0}, 1.0);
    renderer.draw(window, vertices(one.bodies), plain, no_lines, one.batch);
    const auto per_px = static_cast<float>(one.discs[0].light_per_px);
    const double r_px = 100.0 / std::sqrt(99.0);
    CHECK(std::abs(one.discs[0].radius_px - r_px) < 1e-9);
    float worst = 0.f;
    for (uint32_t x = 110; x < 146; x++) {
        const double rho = std::hypot(x + 0.5 - 128.0, 0.5);
        const auto coverage = static_cast<float>(std::clamp(r_px + 0.5 - rho, 0.0, 1.0));
        worst = std::max(worst, std::abs(pixel(renderer, x, 96).x - coverage * per_px) / per_px);
    }
    CHECK(worst < 0.05f);
    CHECK(std::abs(luminance_around(renderer, 128, 96, 14) - 1.008f) < 0.01f);
    // The nearest disc there: where its line of sight meets the sphere (just over 9 m away), its
    // coverage and its index
    std::vector<float> nearest = renderer.read_nearest_discs({{128, 96}, {1, 1}});
    const double t = *Disc::hit(one.discs[0], perspective, {128.5, 96.5});
    CHECK(std::abs(nearest[0] - 2.0 * std::log2(t / 10.0)) < 1e-4 && nearest[1] == 1.f
            && nearest[2] == 0.f);

    // As bright as its splat where it turns into it, a pixel and on the whole, at any size of the
    // splats: a disc 1% wider than one, over places on a pixel (the anti-aliased coverages of one
    // a pixel wide add up to 0.9 to 1.1 of its area by where it sits)
    for (const uint8_t diameter_px : {1, 5, 12}) {
        HdrRenderer::Frame sized = plain;
        sized.body_diameter_px = diameter_px;
        float disc_light = 0.f, splat_light = 0.f;
        for (int k = 0; k < 16; k++) {
            const sf::Vector2f offset(0.25f * static_cast<float>(k % 4),
                    0.25f * static_cast<float>(k / 4));
            DiscScene just;
            just.add(perspective, depth, {0.1 * offset.x, 0.1 * offset.y, 10.0},
                    0.0505 * diameter_px, 0, false, Cue::SIZE_NEUTRAL, false, diameter_px);
            renderer.draw(window, vertices(just.bodies), sized, no_lines, just.batch);
            disc_light += luminance_around(renderer, 128, 96, 9);
            const float disc_px = pixel(renderer, 128, 96).x;
            renderer.draw(window, vertices({{.pos = sf::Vector2f(128.f, 96.f) + offset}}), sized);
            splat_light += luminance_around(renderer, 128, 96, 9);
            CHECK(diameter_px == 1
                    || std::abs(disc_px / pixel(renderer, 128, 96).x - 1.f) < 0.03f);
        }
        CHECK(std::abs(disc_light / splat_light - 1.f) < 0.01f);
    }
    // A small disc gives its light wherever it is on the pixels, as nearly as its anti-aliased
    // coverages add up to its area, in both projections alike
    for (const Kind kind : {Kind::PERSPECTIVE, Kind::ORTHOGRAPHIC}) {
        const Projection projection = disc_projection(kind);
        const Cue::Depth its_depth = kind == Kind::PERSPECTIVE ? depth
                                                               : Cue::orthographic_depth(10.0, 8.0);
        for (const double radius_px : {0.505, 0.7, 1.0, 1.5}) {
            float lowest = std::numeric_limits<float>::infinity(), highest = 0.f, sum = 0.f;
            for (int k = 0; k < 64; k++) {
                DiscScene small;
                small.add(projection, its_depth,
                        {0.0125 * (k % 8), 0.0125 * (k / 8), 10.0}, 0.1 * radius_px);
                renderer.draw(window, vertices(small.bodies), plain, no_lines, small.batch);
                const float light = luminance_around(renderer, 128, 96, 5);
                lowest = std::min(lowest, light);
                highest = std::max(highest, light);
                sum += light;
            }
            CHECK(lowest > 0.9f && highest < 1.14f && std::abs(sum / 64.f - 1.f) < 0.01f);
        }
    }

    // Off the axis an ellipse: every pixel whose centre and neighbours' centres the line of sight
    // through meets the sphere (Disc::hit()) wholly covered at that depth, none where none does
    DiscScene off;
    off.add(perspective, depth, {7.0, -3.0, 12.0}, 2.0);
    renderer.draw(window, vertices(off.bodies), plain, no_lines, off.batch);
    const sf::IntRect bounds({160, 44}, {56, 52});  // round the disc's: (168, 53) to (208, 88)
    nearest = renderer.read_nearest_discs(bounds);
    bool silhouette = true;
    int inside = 0, outside = 0;
    for (int y = 0; y < bounds.size.y; y++) {
        for (int x = 0; x < bounds.size.x; x++) {
            const sf::Vector2<double> centre(bounds.position.x + x + 0.5,
                    bounds.position.y + y + 0.5);
            int hits = 0;
            for (const double dx : {-1.0, 0.0, 1.0}) {
                for (const double dy : {-1.0, 0.0, 1.0}) {
                    const sf::Vector2<double> at = centre + sf::Vector2<double>(dx, dy);
                    hits += Disc::hit(off.discs[0], perspective, at).has_value();
                }
            }
            const float* n = &nearest[4 * (y * bounds.size.x + x)];
            if (hits == 9) {
                const double h = *Disc::hit(off.discs[0], perspective, centre);
                silhouette &= n[1] == 1.f && std::abs(n[0] - 2.0 * std::log2(h / 10.0)) < 1e-3;
                inside++;
            }
            else if (hits == 0) {
                silhouette &= n[1] == 0.f;
                outside++;
            }
        }
    }
    CHECK(silhouette && inside > 700 && outside > 1000);

    // Bodies behind the disc hidden, in front of it added, beside it as they are
    DiscScene hiding = one;
    const auto point = [&](sf::Vector2f pos, double distance) {
        return Body{.pos = pos, .depth = depth.code(Vec(0.0, 0.0, distance))};
    };
    hiding.bodies.push_back(point({128.5f, 96.5f}, 15.0));
    hiding.bodies.push_back(point({126.5f, 94.5f}, 5.0));
    hiding.bodies.push_back(point({30.5f, 30.5f}, 50.0));
    renderer.draw(window, vertices(hiding.bodies), plain, no_lines, hiding.batch);
    CHECK(near(pixel(renderer, 128, 96), {per_px, per_px, per_px}, 1e-5f)
            && near(pixel(renderer, 126, 94), sf::Vector3f(1.f, 1.f, 1.f) * (1.f + per_px), 1e-5f)
            && pixel(renderer, 30, 30) == sf::Vector3f(1.f, 1.f, 1.f));
    // A dark disc, a black hole's (Cue::SIZE_DARK): no light, and what is behind it hidden all the
    // same; a dark point no light either
    DiscScene dark;
    dark.add(perspective, depth, {0.0, 0.0, 10.0}, 1.0, 0, false, Cue::SIZE_DARK);
    dark.bodies.push_back(point({128.5f, 96.5f}, 15.0));
    dark.bodies.push_back({.pos = {30.5f, 30.5f}, .size = Cue::SIZE_DARK});
    renderer.draw(window, vertices(dark.bodies), plain, no_lines, dark.batch);
    CHECK(luminance_around(renderer, 128, 96, 14) == 0.f
            && pixel(renderer, 30, 30) == sf::Vector3f());

    // A body with a radius (BodyVertex::SIZED) has no point among the others'
    Body eye_inside = point({128.5f, 96.5f}, 0.5);
    eye_inside.depth |= BodyVertex::SIZED;
    renderer.draw(window, vertices({eye_inside, point({30.5f, 30.5f}, 50.0)}), plain);
    CHECK(pixel(renderer, 128, 96) == sf::Vector3f() && pixel(renderer, 30, 30).x == 1.f);

    // A disc behind another: hidden where that one covers, itself beside it
    DiscScene two = one;
    two.add(perspective, depth, {1.2, 0.0, 14.0}, 1.5, 1);
    renderer.draw(window, vertices(two.bodies), plain, no_lines, two.batch);
    const std::vector<float> front = renderer.read_nearest_discs({{128, 96}, {1, 1}});
    const std::vector<float> back = renderer.read_nearest_discs({{145, 96}, {1, 1}});
    CHECK(front[2] == 0.f && back[2] == 1.f && back[1] == 1.f
            && near(pixel(renderer, 128, 96), {per_px, per_px, per_px}, 1e-5f)
            && pixel(renderer, 145, 96).x > 0.f);

    // Orthographic: a circle of R scale, depths behind the front plane, two radii in front
    const Projection ortho = disc_projection(Kind::ORTHOGRAPHIC);
    const Cue::Depth ortho_depth = Cue::orthographic_depth(10.0, 8.0);
    DiscScene flat;
    flat.add(ortho, ortho_depth, {0.0, 0.0, 10.0}, 1.0);
    flat.bodies.push_back({.pos = {128.5f, 96.5f}, .depth = ortho_depth.code(Vec(0.0, 0.0, 11.0))});
    flat.bodies.push_back({.pos = {126.5f, 96.5f}, .depth = ortho_depth.code(Vec(0.0, 0.0, 8.5))});
    renderer.draw(window, vertices(flat.bodies), plain, no_lines, flat.batch);
    const auto flat_px = static_cast<float>(1.0 / (std::numbers::pi * (100.0 + 1.0 / 12.0)));
    CHECK(std::abs(flat.discs[0].radius_px - 10.0) < 1e-12
            && near(pixel(renderer, 128, 96), {flat_px, flat_px, flat_px}, 1e-5f)
            && near(pixel(renderer, 126, 96), sf::Vector3f(1.f, 1.f, 1.f) * (1.f + flat_px), 1e-5f)
            && pixel(renderer, 116, 96).x == 0.f && pixel(renderer, 120, 96).x > 0.f);

    // Lit by a star of 10 m 100 m to the right of its centre ((R / r)^2 = 0.01, as lights over
    // d_t): each pixel 1.5 max(0, n.l) of that times its light glowing, n the sphere's normal
    // where the pixel centre's line of sight meets it (or the limb's beside it), the night half
    // dark, in both projections; on the whole 1/pi of it (half phase) in orthographic, less in
    // perspective from 10 radii, which see less than a hemisphere
    HdrRenderer::Frame sunlit = plain;
    sunlit.light_count = 1;
    sunlit.lights[0] = {10.f, 0.f, 1.f, 1.f};
    for (const Kind kind : {Kind::PERSPECTIVE, Kind::ORTHOGRAPHIC}) {
        const Projection projection = disc_projection(kind);
        const Cue::Depth lit_depth = kind == Kind::PERSPECTIVE ? depth : ortho_depth;
        DiscScene glowing, lit;
        glowing.add(projection, lit_depth, {0.0, 0.0, 10.0}, 1.0);
        lit.add(projection, lit_depth, {0.0, 0.0, 10.0}, 1.0, 0, false, Cue::SIZE_NEUTRAL, true);
        renderer.draw(window, vertices(glowing.bodies), sunlit, no_lines, glowing.batch);
        const sf::IntRect box({114, 82}, {29, 29});
        const std::vector<float> glow = renderer.read_image(box);
        renderer.draw(window, vertices(lit.bodies), sunlit, no_lines, lit.batch);
        const std::vector<float> shaded = renderer.read_image(box);
        const Vec centre(0.0, 0.0, 10.0);
        float worst = 0.f, glow_total = 0.f, lit_total = 0.f;
        for (int y = 0; y < box.size.y; y++) {
            for (int x = 0; x < box.size.x; x++) {
                const sf::Vector2<double> px(box.position.x + x + 0.5, box.position.y + y + 0.5);
                Vec n;
                if (kind == Kind::ORTHOGRAPHIC) {
                    const double qx = (px.x - 128.0) / 10.0, qy = (px.y - 96.0) / 10.0;
                    n = Vec(qx, qy, -std::sqrt(std::max(1.0 - qx * qx - qy * qy, 0.0)));
                }
                else {
                    const Vec ray = Vec((px.x - 128.0) / 100.0, (px.y - 96.0) / 100.0, 1.0)
                                    / std::hypot((px.x - 128.0) / 100.0, (px.y - 96.0) / 100.0,
                                            1.0);
                    const std::optional<double> t = Disc::hit(glowing.discs[0], projection, px);
                    n = ray * (t ? *t : ray.dot(centre)) - centre;
                }
                const double shade = 1.5 * std::max(n.x / std::sqrt(n.dot(n)), 0.0) * 0.01;
                const float g = glow[4 * (y * box.size.x + x)];
                const float l = shaded[4 * (y * box.size.x + x)];
                worst = std::max(worst, std::abs(l - g * static_cast<float>(shade)));
                glow_total += g;
                lit_total += l;
            }
        }
        CHECK(worst < 1e-4f * 0.015f * per_px);
        const float half_phase = lit_total / glow_total / (0.01f / std::numbers::pi_v<float>);
        CHECK(kind == Kind::ORTHOGRAPHIC ? std::abs(half_phase - 1.f) < 0.01f
                                         : half_phase > 0.9f && half_phase < 0.97f);
        CHECK(shaded[4 * (14 * box.size.x + 10)] == 0.f
                && shaded[4 * (14 * box.size.x + 18)] > 0.f);
    }

    // Selected: its own colour, the selection over a rim SELECT_RIM_PX wide
    DiscScene selected;
    selected.add(perspective, depth, {0.0, 0.0, 10.0}, 1.0, 1, true);
    renderer.draw(window, vertices(selected.bodies), frame(), no_lines, selected.batch);
    CHECK(near(pixel(renderer, 128, 96), per_px * unit_orange, 1e-5f)
            && alpha(renderer, 128, 96) == 0.f
            && alpha(renderer, 137, 96) == 1.f && alpha(renderer, 133, 96) == 0.f);

    // Trail segments behind it hidden over it, in front shown; likewise world trails' lines
    HdrRenderer::Frame trails = plain;
    trails.trails_fade_s = 1.0;
    trails.frame_time_s = 0.0;
    for (const double distance : {20.0, 5.0}) {
        DiscScene moving = one;
        moving.bodies.push_back(point({100.5f, 96.5f}, distance));
        renderer.reset_trails();
        renderer.draw(window, vertices(moving.bodies), trails, no_lines, moving.batch);
        moving.bodies.back().pos = {156.5f, 96.5f};
        renderer.draw(window, vertices(moving.bodies), trails, no_lines, moving.batch);
        const float over = pixel(renderer, 128, 96).x;
        CHECK(near(pixel(renderer, 110, 96), {1.f, 1.f, 1.f}, 1e-4f)
                && (distance > 10.0 ? over == 0.f : std::abs(over - 1.f) < 1e-4f));
        sf::VertexArray lines(sf::PrimitiveType::Lines);
        append_world_line(lines, {100.5f, 140.5f}, {156.5f, 140.5f}, 0.f, 0, false,
                depth.code(Vec(0.0, 0.0, distance)));
        append_world_line(lines, {100.5f, 96.5f}, {156.5f, 96.5f}, 0.f, 0, false,
                depth.code(Vec(0.0, 0.0, distance)));
        renderer.reset_trails();
        renderer.draw(window, vertices(one.bodies), trails, lines, one.batch);
        CHECK(world_pixel(renderer, 110, 96).x > 0.f && world_pixel(renderer, 128, 140).x > 0.f
                && (distance > 10.0 ? world_pixel(renderer, 128, 96).x == 0.f
                                    : world_pixel(renderer, 128, 96).x > 0.f));
    }
    // At the white point a disc keeps its hue at full brightness, where a body turns white
    HdrRenderer::Frame white = frame();
    white.locked_white = per_px;
    sf::Image image;
    DiscScene hue;
    hue.add(perspective, depth, {0.0, 0.0, 10.0}, 1.0, 1);
    window.clear(sf::Color::Black);
    renderer.draw(window, vertices(hue.bodies), white, no_lines, hue.batch);
    window.display();
    image = window.getTexture().copyToImage();
    const sf::Color shown = image.getPixel({128, 96});
    CHECK(shown.r >= 250 && shown.b < 120);
    // Its row the same at a white point 2^30 times as low, far below the curve's softening, as a
    // surface near the eye spreads its light thinly: GLSL's asinh, 0 there in single precision,
    // had made the curve 0 / 0 (which the disc's centre passed, min(NaN, 1) being 1), and with
    // bloom every pixel it reached saturated; it stays dark far from the disc
    const float faint_light = std::exp2(-30.f);
    renderer.set_groups(
            std::vector{group(sf::Color::White), group(orange), group(orange, faint_light)});
    white.locked_white = per_px * faint_light;
    DiscScene faint_hue;
    faint_hue.add(perspective, depth, {0.0, 0.0, 10.0}, 1.0, 2);
    const auto shoot = [&](const HdrRenderer::Frame& f) {
        window.clear(sf::Color::Black);
        renderer.draw(window, vertices(faint_hue.bodies), f, no_lines, faint_hue.batch);
        window.display();
        return window.getTexture().copyToImage();
    };
    const sf::Image faint_image = shoot(white);
    int row_error = 0;
    for (uint32_t x = 90; x < 166; x++) {
        const sf::Color a = image.getPixel({x, 96}), b = faint_image.getPixel({x, 96});
        row_error = std::max({row_error, std::abs(a.r - b.r), std::abs(a.g - b.g),
                std::abs(a.b - b.b)});
    }
    CHECK(row_error <= 2);
    HdrRenderer::Frame bloomed = white;
    bloomed.bloom = true;
    const sf::Color corner = shoot(bloomed).getPixel({10, 10});
    CHECK(corner.r == 0 && corner.g == 0 && corner.b == 0);
    // A dim disc alone sets the white point (within its bin, up to its upper edge), and so does a
    // dim body
    CHECK(per_px < 1.f / 256.f);
    renderer.set_groups(std::vector{group(sf::Color::White), group(sf::Color::White, 0.25f)});
    renderer.resize(SIZE);  // the exposure snaps to it
    DiscScene dim;
    dim.add(perspective, depth, {0.0, 0.0, 10.0}, 1.0);
    renderer.draw(window, vertices(dim.bodies), frame(), no_lines, dim.batch);
    const float dim_white = renderer.read_white_point() / per_px;
    renderer.resize(SIZE);
    Body faint = point({30.5f, 30.5f}, 10.0);
    faint.group = 1;
    renderer.draw(window, vertices({faint}), frame());
    const float faint_white = renderer.read_white_point() / 0.25f;
    for (const float over : {dim_white, faint_white}) {
        CHECK(over >= 1.f && over < std::exp2(1.f / EXPOSURE_BINS_PER_OCTAVE) + 1e-3f);
    }
}

// Shadows on lit discs (Shadow.hpp), in both projections: a moon's on its planet pixel by pixel
// against Shadow::Cone::visible(), with its umbra, its penumbra and the light beside them; a
// ring's on its planet and the planet seen through it against Shadow::Ring::passes(), the ring
// in another row of the rings' texture too; a disc that nothing shadows as without
void test_shadows(HdrRenderer& renderer, sf::RenderTexture& window) {
    using Kind = Projection::Kind;
    using Vec = Projection::Vec;
    using Constants::Graphics::RING_BINS;
    renderer.set_groups(std::vector{group(sf::Color::White)});
    static const sf::VertexArray no_lines;
    HdrRenderer::Frame sunlit = frame(ColorMode::WHITE);
    sunlit.locked_white = 1.f;
    // The view's world is its camera's: a planet of 1 m 10 m down the axis, d_t; a star of 5 m
    // 100 m to its right; a moon of 0.4 m between them, towards the eye, so that its shadow is on
    // the lit half in view
    sunlit.light_count = 1;
    sunlit.lights[0] = {10.f, 0.f, 1.f, 0.5f};
    const Vec planet(0.0, 0.0, 10.0);
    const std::vector<Lighting::Star> stars{{.position = Vec(100.0, 0.0, 10.0), .radius_m = 5.0}};
    const Vec moon = planet + Vec(2.4, 0.2, -0.5);
    const double moon_radius = 0.4, inverse_target = 0.1;
    const float light_max = 1.5f * 0.0025f;  // 1.5 (R / r)^2
    const sf::IntRect box({114, 82}, {29, 29});
    const std::vector<uint8_t> shown{1};

    // The system's bodies: the star, the planet, the moon, then ring particles round the planet,
    // covering half of a ring from 1.3 to 2.4 m in a tilted plane
    std::vector<Vec> positions{stars[0].position, planet, moon};
    std::vector<double> masses{2e30, 6e29, 7e22};  // the planet's pull the strongest round it
    std::vector<uint8_t> groups{0, 0, 0};
    const std::vector<Shadow::Caster> casters{
            {.index = 0, .radius_m = 5.0, .mass = masses[0], .star = true},
            {.index = 1, .radius_m = 1.0, .mass = masses[1], .star = false},
            {.index = 2, .radius_m = moon_radius, .mass = masses[2], .star = false}};
    Shadow::Scene moon_scene(casters, groups, {0.0});
    moon_scene.measure(positions.data(), masses.data());
    constexpr uint32_t PARTICLES = 20'000;
    constexpr double INNER = 1.3, OUTER = 2.4;
    const Vec normal = Vec(0.3, 1.0, 0.3).normalized();
    const Vec u = normal.cross(Vec(0.0, 0.0, 1.0)).normalized(), v = normal.cross(u);
    std::mt19937 random(8);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::vector<Vec> ring_positions{stars[0].position, planet};
    for (uint32_t i = 0; i < PARTICLES; i++) {
        const double r = std::sqrt(INNER * INNER + (OUTER * OUTER - INNER * INNER) * unit(random));
        const double angle = 2.0 * std::numbers::pi * unit(random);
        ring_positions.push_back(planet + r * (std::cos(angle) * u + std::sin(angle) * v));
    }
    std::vector<double> ring_masses(ring_positions.size(), 0.0);
    ring_masses[0] = masses[0];
    ring_masses[1] = masses[1];
    std::vector<uint8_t> ring_groups(ring_positions.size(), 1);
    ring_groups[0] = ring_groups[1] = 0;
    const double particle = 0.5 * std::numbers::pi * (OUTER * OUTER - INNER * INNER) / PARTICLES;
    Shadow::Scene ring_scene({casters[0], casters[1]}, ring_groups, {0.0, particle});
    ring_scene.measure(ring_positions.data(), ring_masses.data());
    CHECK(ring_scene.rings().size() == 1);
    const Shadow::Ring ring = ring_scene.rings().at(0);
    const std::vector<uint8_t> both_shown{1, 1};

    for (const Kind kind : {Kind::PERSPECTIVE, Kind::ORTHOGRAPHIC}) {
        const Projection projection = disc_projection(kind);
        const Cue::Depth depth = kind == Kind::PERSPECTIVE ? Cue::depth(10.0, true)
                                                           : Cue::orthographic_depth(10.0, 8.0);
        // The pixels' normals on the sphere, as the lit disc's test has them
        DiscScene glowing;
        glowing.add(projection, depth, planet, 1.0);
        renderer.draw(window, vertices(glowing.bodies), sunlit, no_lines, glowing.batch);
        const std::vector<float> glow = renderer.read_image(box);
        const auto normal_at = [&](int x, int y) {
            const sf::Vector2<double> px(box.position.x + x + 0.5, box.position.y + y + 0.5);
            Vec n;
            if (kind == Kind::ORTHOGRAPHIC) {
                const double qx = (px.x - 128.0) / 10.0, qy = (px.y - 96.0) / 10.0;
                n = Vec(qx, qy, -std::sqrt(std::max(1.0 - qx * qx - qy * qy, 0.0)));
            }
            else {
                const Vec ray = Vec((px.x - 128.0) / 100.0, (px.y - 96.0) / 100.0, 1.0)
                                / std::hypot((px.x - 128.0) / 100.0, (px.y - 96.0) / 100.0, 1.0);
                const std::optional<double> t = Disc::hit(glowing.discs[0], projection, px);
                n = ray * (t ? *t : ray.dot(planet)) - planet;
            }
            return n / std::sqrt(n.dot(n));
        };
        const auto shade_at = [&](Vec n) {
            const Vec to_light = stars[0].position - planet;
            return 1.5 * std::max(n.dot(to_light) / to_light.length(), 0.0) * 0.0025;
        };
        const auto drawn = [&](const Shadow::Frame& shadows, uint32_t body) {
            DiscScene lit;
            lit.add(projection, depth, planet, 1.0, 0, false, Cue::SIZE_NEUTRAL, true);
            shadows.append_disc(lit.batch.shadows, body, planet, 1.0, projection, inverse_target);
            renderer.draw(window, vertices(lit.bodies), sunlit, no_lines, lit.batch);
            return renderer.read_image(box);
        };
        DiscScene unshadowed;
        unshadowed.add(projection, depth, planet, 1.0, 0, false, Cue::SIZE_NEUTRAL, true);
        renderer.draw(window, vertices(unshadowed.bodies), sunlit, no_lines, unshadowed.batch);
        const std::vector<float> plain = renderer.read_image(box);

        // A body's shadow on the planet in a star's light, against Shadow::Cone::visible(): the
        // largest difference over the light of a pixel facing the star, and the pixels the star
        // lights that are in the umbra (dark), in the penumbra, and in full light (as without)
        struct Eclipse {
            float worst = 0.f;
            int dark = 0, partly = 0, full = 0;
        };
        const auto eclipse = [&](const Lighting::Star& star, Vec caster, double caster_radius) {
            HdrRenderer::Frame lit_by = sunlit;
            const Vec at = star.position * inverse_target;
            lit_by.lights[0] = {static_cast<float>(at.x), static_cast<float>(at.y),
                    static_cast<float>(at.z), static_cast<float>(star.radius_m * inverse_target)};
            const std::vector<Vec> its_positions{star.position, planet, caster};
            Shadow::Scene scene({{.index = 0, .radius_m = star.radius_m, .mass = 2e30, .star = true},
                                        {.index = 1, .radius_m = 1.0, .mass = 1e22, .star = false},
                                        {.index = 2, .radius_m = caster_radius, .mass = 1e27,
                                                .star = false}},
                    groups, {0.0});
            const std::vector<double> its_masses{2e30, 1e22, 1e27};
            scene.measure(its_positions.data(), its_masses.data());
            const std::vector<Lighting::Star> its_stars{star};
            const Shadow::Frame shadows =
                    scene.frame(its_positions.data(), its_stars, projection, shown);
            std::vector<float> images[2];
            for (const bool shadowed : {false, true}) {
                DiscScene lit;
                lit.add(projection, depth, planet, 1.0, 0, false, Cue::SIZE_NEUTRAL, true);
                if (shadowed) {
                    shadows.append_disc(lit.batch.shadows, 1, planet, 1.0, projection,
                            inverse_target);
                }
                renderer.draw(window, vertices(lit.bodies), lit_by, no_lines, lit.batch);
                images[shadowed] = renderer.read_image(box);
            }
            const Shadow::Cone shadow = Shadow::cone(star, caster, caster_radius);
            const Vec to_light = star.position - planet;
            const double r = to_light.length();
            const double light = 1.5 * (star.radius_m / r) * (star.radius_m / r);
            Eclipse result;
            for (int y = 0; y < box.size.y; y++) {
                for (int x = 0; x < box.size.x; x++) {
                    const Vec n = normal_at(x, y);
                    const double visible = shadow.visible(planet + n);
                    const size_t px = 4 * (y * box.size.x + x);
                    const float eclipsed = images[1][px], lit = images[0][px];
                    const auto expected = static_cast<float>(
                            glow[px] * light * std::max(n.dot(to_light) / r, 0.0) * visible);
                    result.worst = std::max(result.worst, std::abs(eclipsed - expected));
                    if (lit > 0.f) {
                        result.dark += visible == 0.0 && eclipsed == 0.f;
                        result.full += visible == 1.0 && eclipsed == lit;
                        result.partly += visible > 0.0 && visible < 1.0 && eclipsed > 0.f
                                         && eclipsed < lit;
                    }
                }
            }
            result.worst /= static_cast<float>(light) * glow[4 * (14 * box.size.x + 14)];
            return result;
        };
        // The moon's shadow
        const Eclipse by_moon = eclipse(stars[0], moon, moon_radius);
        CHECK(by_moon.worst < 2e-3f);
        CHECK(by_moon.dark >= 2 && by_moon.partly >= 8 && by_moon.full > 60);
        // At the scale of a moon at the edge of its planet's shadow: from it the planet 0.1 rad
        // wide and the star a hundredth of that, 50,000 d_t away, the penumbra's band across its
        // disc (the difference of the two angles from the drivers' arc functions, good to 1e-4,
        // made rings of it)
        const Vec giant = planet + Vec(430.0, -45.0, 0.0);
        const Eclipse by_giant =
                eclipse({.position = giant + Vec(5e5, 0.0, 0.0), .radius_m = 465.0}, giant, 45.0);
        CHECK(by_giant.worst < 2e-3f);
        CHECK(by_giant.dark > 20 && by_giant.partly > 20 && by_giant.full > 20);
        {
            // Two stars, one moon before the first and two before the second: each star's light
            // less its own moons' shadows
            const std::vector<Lighting::Star> two{stars[0],
                    {.position = Vec(0.0, -100.0, 10.0), .radius_m = 5.0}};
            const std::vector<Vec> its_positions{two[0].position, two[1].position, planet, moon,
                    planet + Vec(0.3, -2.4, -0.6), planet + Vec(-0.9, -2.2, -0.4)};
            const std::vector<double> radii{5.0, 5.0, 1.0, moon_radius, 0.4, 0.35};
            const std::vector<double> its_masses{2e30, 2e30, 1e27, 1e22, 1e22, 1e22};
            std::vector<Shadow::Caster> its_casters;
            for (uint32_t i = 0; i < 6; i++) {
                its_casters.push_back({.index = i, .radius_m = radii[i], .mass = its_masses[i],
                        .star = i < 2});
            }
            const std::vector<uint8_t> its_groups(6, 0);
            Shadow::Scene scene(its_casters, its_groups, {0.0});
            scene.measure(its_positions.data(), its_masses.data());
            HdrRenderer::Frame lit_by = sunlit;
            lit_by.light_count = 2;
            lit_by.lights[1] = {0.f, -10.f, 1.f, 0.5f};
            DiscScene lit;
            lit.add(projection, depth, planet, 1.0, 0, false, Cue::SIZE_NEUTRAL, true);
            scene.frame(its_positions.data(), two, projection, shown)
                    .append_disc(lit.batch.shadows, 2, planet, 1.0, projection, inverse_target);
            const sf::Glsl::Vec4 counts = lit.batch.shadows.at(2);
            CHECK(counts.x == 1.f && counts.y == 2.f && counts.z == 0.f && counts.w == 0.f);
            renderer.draw(window, vertices(lit.bodies), lit_by, no_lines, lit.batch);
            const std::vector<float> image = renderer.read_image(box);
            const Shadow::Cone cones[3] = {Shadow::cone(two[0], its_positions[3], radii[3]),
                    Shadow::cone(two[1], its_positions[4], radii[4]),
                    Shadow::cone(two[1], its_positions[5], radii[5])};
            float two_worst = 0.f;
            int shadowed[3] = {};
            for (int y = 0; y < box.size.y; y++) {
                for (int x = 0; x < box.size.x; x++) {
                    const Vec n = normal_at(x, y);
                    double light = 0.0;
                    for (int star = 0; star < 2; star++) {
                        const Vec to_light = (two[star].position - planet).normalized();
                        double visible = cones[star].visible(planet + n);
                        if (star == 1) {
                            visible *= cones[2].visible(planet + n);
                        }
                        light += 1.5 * std::max(n.dot(to_light), 0.0) * 0.0025 * visible;
                    }
                    const size_t px = 4 * (y * box.size.x + x);
                    two_worst = std::max(two_worst,
                            std::abs(image[px] - static_cast<float>(glow[px] * light)));
                    for (int c = 0; c < 3; c++) {
                        shadowed[c] += glow[px] > 0.f && cones[c].visible(planet + n) < 0.5;
                    }
                }
            }
            CHECK(two_worst < 2e-3f * light_max * glow[4 * (14 * box.size.x + 14)]);
            CHECK(shadowed[0] >= 4 && shadowed[1] >= 4 && shadowed[2] >= 4);
        }

        // Nothing in the way: the same picture as without shadows, to the bit
        std::vector<Vec> apart = positions;
        apart[2] = planet + Vec(0.0, 30.0, 0.0);
        Shadow::Scene apart_scene(casters, groups, {0.0});
        apart_scene.measure(apart.data(), masses.data());
        CHECK(drawn(apart_scene.frame(apart.data(), stars, projection, shown), 1) == plain);

        // The ring's shadow on the planet, and the planet through the ring; the ring in the
        // texture's second row as in its first
        const Shadow::Frame ring_frame =
                ring_scene.frame(ring_positions.data(), stars, projection, both_shown);
        const Vec to_light = (stars[0].position - planet).normalized();
        for (const int row : {0, 1}) {
            std::vector<float> texels(4 * RING_BINS * row, 0.7f);  // another ring's before it
            const std::vector<float> its = ring_scene.ring_texels();
            texels.insert(texels.end(), its.begin(), its.end());
            renderer.set_rings(texels);
            DiscScene lit;
            lit.add(projection, depth, planet, 1.0, 0, false, Cue::SIZE_NEUTRAL, true);
            ring_frame.append_disc(lit.batch.shadows, 1, planet, 1.0, projection, inverse_target);
            CHECK(lit.batch.shadows.at(0).w == 1.f);
            lit.batch.shadows[0].w = static_cast<float>(row + 1);
            renderer.draw(window, vertices(lit.bodies), sunlit, no_lines, lit.batch);
            const std::vector<float> ringed = renderer.read_image(box);
            float ring_worst = 0.f;
            int shadowed = 0, veiled = 0, clear = 0;
            for (int y = 0; y < box.size.y; y++) {
                for (int x = 0; x < box.size.x; x++) {
                    const Vec n = normal_at(x, y);
                    const Vec place = planet + n;
                    const double lit_by = ring.passes(n, to_light, 1e30);
                    const double seen =
                            kind == Kind::ORTHOGRAPHIC
                                    ? ring.passes(n, Vec(0.0, 0.0, -1.0), 1e30)
                                    : ring.passes(n, -place / place.length(), place.length());
                    const size_t at = 4 * (y * box.size.x + x);
                    const auto expected =
                            static_cast<float>(glow[at] * shade_at(n) * lit_by * seen);
                    ring_worst = std::max(ring_worst, std::abs(ringed[at] - expected));
                    if (plain[at] > 0.f) {
                        shadowed += lit_by < 0.9 && ringed[at] < plain[at];
                        veiled += seen < 0.9 && ringed[at] < plain[at];
                        clear += lit_by == 1.0 && seen == 1.0 && ringed[at] == plain[at];
                    }
                }
            }
            // A pixel seen through the ring where its covered share changes by a tenth from one
            // annulus to the next (its particles' counting noise) takes the float's error in where
            // its line crosses the plane: 1.8% of that pixel's light on NVIDIA
            CHECK(ring_worst < 4e-3f * light_max * glow[4 * (14 * box.size.x + 14)]);
            CHECK(shadowed > 10 && veiled > 10 && clear > 10);
        }
        renderer.set_rings(std::vector<float>(4 * RING_BINS));
    }
}
}  // namespace


void Tests::disc_pass(HdrRenderer& renderer, sf::RenderTexture& window) {
    RUN(test_discs, renderer, window);
    RUN(test_shadows, renderer, window);
}
