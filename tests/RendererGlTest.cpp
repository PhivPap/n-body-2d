#include <GL/gl.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <vector>

#include "Camera/Camera.hpp"
#include "Check.hpp"
#include "Constants/Constants.hpp"
#include "Logger/Logger.hpp"
#include "Render/BodyVertex.hpp"
#include "Render/Colors.hpp"
#include "Render/Cue.hpp"
#include "Render/Disc.hpp"
#include "Render/FloatTarget.hpp"
#include "Render/Grid.hpp"
#include "Render/HdrRenderer.hpp"
#include "Render/Lighting.hpp"
#include "Render/Shadow.hpp"
#include "Render/RenderGroups.hpp"
#include "Render/ToneMath.hpp"
#include "SFML/Window/Context.hpp"

using ColorMode = Config::Graphics::ColorMode;


namespace {
constexpr sf::Vector2u SIZE(256, 192);  // not a multiple of the exposure blocks' 8 px

// A body to draw: its window position, render group, highlight, its speed and line-of-sight
// velocity (m/s), and its cues' codes
struct Body {
    sf::Vector2f pos;
    uint8_t group = 0;
    bool highlight = false;
    sf::Vector2f velocity{};
    uint16_t depth = Cue::DEPTH_NEUTRAL;
    uint8_t size = Cue::SIZE_NEUTRAL;
};

sf::VertexArray vertices(const std::vector<Body>& bodies) {
    sf::VertexArray array(sf::PrimitiveType::Points, bodies.size());
    for (size_t i = 0; i < bodies.size(); i++) {
        array[i].position = bodies[i].pos;
        array[i].texCoords = bodies[i].velocity;
        BodyVertex::set_group(array[i], bodies[i].group);
        BodyVertex::set_highlight(array[i], bodies[i].highlight);
        BodyVertex::set_depth(array[i], bodies[i].depth);
        BodyVertex::set_size(array[i], bodies[i].size);
    }
    return array;
}

// A world trail's line from `from` to `to`, `age_s` old, `half_width` px to each side with `light`
// on a pixel, or below 0 minus its share of full brightness, as WorldTrails::segments() gives it
// outside Doppler
void append_world_line(sf::VertexArray& lines, sf::Vector2f from, sf::Vector2f to, float age_s,
        uint8_t group = 0, bool highlight = false, uint16_t depth = Cue::DEPTH_NEUTRAL,
        uint8_t size = Cue::SIZE_NEUTRAL, float half_width = 0.5f, float light = 1.f) {
    sf::Vertex vertex;
    BodyVertex::set_group(vertex, group);
    BodyVertex::set_highlight(vertex, highlight);
    BodyVertex::set_depth(vertex, depth);
    BodyVertex::set_size(vertex, size);
    vertex.texCoords = {half_width, light};
    vertex.position = from;
    lines.append(vertex);
    vertex.texCoords = {0.f, age_s};
    vertex.position = to;
    lines.append(vertex);
}

// `count` bodies at the centre of pixel (x, y), where a tent splat puts all of its light
std::vector<Body> stack(uint32_t x, uint32_t y, uint32_t count, uint8_t group = 0) {
    return std::vector<Body>(count, Body{.pos = {x + 0.5f, y + 0.5f}, .group = group});
}

HdrRenderer::Frame frame(ColorMode mode = ColorMode::GROUPS) {
    return {.color_mode = mode, .body_diameter_px = 1, .trails_fade_s = 0.0, .paused = false,
            .frame_time_s = 0.01, .velocity_scale = 1.f, .exposure_ev = 0.0,
            .locked_white = std::nullopt, .stretch = 1.f, .bloom = false};
}

RenderGroup group(sf::Color color, float brightness = 1.f, bool visible = true) {
    return {.name = "", .count = 1, .color = color, .brightness = brightness, .visible = visible,
            .in_legend = true};
}

// A pixel of the HDR image the last frame showed
sf::Vector3f pixel(HdrRenderer& renderer, uint32_t x, uint32_t y) {
    const std::vector<float> rgba =
            renderer.read_image({{static_cast<int>(x), static_cast<int>(y)}, {1, 1}});
    return {rgba[0], rgba[1], rgba[2]};
}

// A pixel's alpha in the HDR image the last frame showed
float alpha(HdrRenderer& renderer, uint32_t x, uint32_t y) {
    return renderer.read_image({{static_cast<int>(x), static_cast<int>(y)}, {1, 1}})[3];
}

// A pixel of the last frame's world trails: their light as shown, and alpha
sf::Vector3f world_pixel(HdrRenderer& renderer, uint32_t x, uint32_t y) {
    const std::vector<float> rgba =
            renderer.read_world_trails({{static_cast<int>(x), static_cast<int>(y)}, {1, 1}});
    return {rgba[0], rgba[1], rgba[2]};
}

float world_alpha(HdrRenderer& renderer, uint32_t x, uint32_t y) {
    return renderer.read_world_trails({{static_cast<int>(x), static_cast<int>(y)}, {1, 1}})[3];
}

// The image's luminance summed over a square around (x, y)
float luminance_around(HdrRenderer& renderer, uint32_t x, uint32_t y, int radius) {
    const std::vector<float> rgba = renderer.read_image({{static_cast<int>(x) - radius,
            static_cast<int>(y) - radius}, {2 * radius + 1, 2 * radius + 1}});
    float sum = 0.f;
    for (size_t k = 0; k < rgba.size(); k += 4) {
        sum += Colors::luminance({rgba[k], rgba[k + 1], rgba[k + 2]});
    }
    return sum;
}

bool near(sf::Vector3f a, sf::Vector3f b, float relative) {
    const float scale = std::max({std::abs(b.x), std::abs(b.y), std::abs(b.z), 1e-6f});
    return std::abs(a.x - b.x) <= relative * scale && std::abs(a.y - b.y) <= relative * scale
           && std::abs(a.z - b.z) <= relative * scale;
}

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

// A view from the origin down +z, x right and y down, its axis at the window's centre: perspective
// at a focal length of 100 px, or orthographic at 10 px/m; the target 10 m away
Projection disc_projection(Projection::Kind kind = Projection::Kind::PERSPECTIVE) {
    using Kind = Projection::Kind;
    return {.kind = kind, .eye = {}, .right = {1.0, 0.0, 0.0}, .down = {0.0, 1.0, 0.0},
            .forward = {0.0, 0.0, 1.0}, .scale = kind == Kind::PERSPECTIVE ? 100.0 : 10.0,
            .axis_px = {SIZE.x / 2.0, SIZE.y / 2.0}, .near_m = 0.01, .reference_scale = 10.0};
}

// Discs and the bodies they go with, as Graphics gives them to the renderer
struct DiscScene {
    std::vector<Body> bodies;
    Disc::Batch batch;
    std::vector<Disc::Disc> discs;

    // A sphere at camera coordinates `centre`, its body of `group` last in `bodies`, among splats
    // `body_diameter_px` wide
    void add(const Projection& projection, const Cue::Depth& depth, Projection::Vec centre,
            double radius_m, uint8_t group = 0, bool highlight = false,
            uint8_t size = Cue::SIZE_NEUTRAL, bool lit = false, double body_diameter_px = 1.0) {
        const sf::Vector2<double> window_size(SIZE);
        const std::optional<Disc::Disc> disc =
                Disc::make({.projection = projection, .body_diameter_px = body_diameter_px},
                        static_cast<uint32_t>(bodies.size()), centre, radius_m, window_size);
        CHECK(disc.has_value());
        const Projection::Vec w = projection.camera_to_window(centre);
        bodies.push_back({.pos = {static_cast<float>(w.x), static_cast<float>(w.y)},
                .group = group, .highlight = highlight,
                .depth = static_cast<uint16_t>(depth.code(centre, radius_m) | BodyVertex::SIZED),
                .size = size});
        Disc::append(batch, *disc, vertices({bodies.back()})[0], projection, depth, window_size,
                lit);
        discs.push_back(*disc);
    }
};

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

// A trail pixel of row 10 as the trail pass keeps it: alpha is the age, -1 - age for the selection
// Lines over the image (orbits) and the discs: a line behind a disc is hidden over it by as much
// as the disc covers its pixels and drawn beside it; one in front of it is drawn over it; one
// that runs from behind it to in front of it is hidden up to where it comes out of the sphere;
// in both projections, where an orthographic line in front of the discs' front plane shows too;
// and without discs in the frame every line is drawn, whatever its depth
void test_lines(HdrRenderer& renderer, sf::RenderTexture& window) {
    using Kind = Projection::Kind;
    renderer.set_groups(std::vector{group(sf::Color::White)});
    HdrRenderer::Frame plain = frame(ColorMode::WHITE);
    plain.locked_white = 1.f;
    static const sf::VertexArray no_lines;
    const sf::Color color(0, 200, 100);
    constexpr uint32_t ROW = 96, FIRST = 102, LAST = 154;
    // The window's row of a line along it, from x = 100.5 to 156.5, with its ends' depth codes,
    // over a frame with the discs of `scene` (dark ones: no light), or without discs
    const auto row = [&](const Projection& projection, const DiscScene* scene, float code_left,
                             float code_right) {
        window.clear(sf::Color::Black);
        if (scene) {
            renderer.draw(window, vertices(scene->bodies), plain, no_lines, scene->batch);
        }
        else {
            renderer.draw(window, vertices(stack(10, 10, 1)), plain);
        }
        sf::VertexArray lines(sf::PrimitiveType::Lines);
        lines.append({{100.5f, ROW + 0.5f}, color, {code_left, 0.f}});
        lines.append({{156.5f, ROW + 0.5f}, color, {code_right, 0.f}});
        renderer.draw_lines(window, lines, projection);
        window.display();
        const sf::Image image = window.getTexture().copyToImage();
        std::vector<int> green(SIZE.x);
        for (uint32_t x = 0; x < SIZE.x; x++) {
            green[x] = image.getPixel({x, ROW}).g;
        }
        return green;
    };
    for (const Kind kind : {Kind::PERSPECTIVE, Kind::ORTHOGRAPHIC}) {
        const bool perspective = kind == Kind::PERSPECTIVE;
        const Projection projection = disc_projection(kind);
        const Cue::Depth depth =
                perspective ? Cue::depth(10.0, true) : Cue::orthographic_depth(10.0, 8.0);
        // A depth's code: d_t over it, or how far behind the front plane it is over d_t
        const auto code = [&](double depth_m) {
            return static_cast<float>(perspective ? 10.0 / depth_m : (depth_m - 8.0) / 10.0);
        };
        // A dark sphere 10 m away on the axis with a radius of 1 m: about 10 px on screen
        DiscScene scene;
        scene.add(projection, depth, {0.0, 0.0, 10.0}, 1.0, 0, false, Cue::SIZE_DARK);
        const std::vector<int> behind = row(projection, &scene, code(15.0), code(15.0));
        const std::vector<float> nearest =
                renderer.read_nearest_discs({{0, static_cast<int>(ROW)}, {256, 1}});
        const std::vector<int> in_front = row(projection, &scene, code(8.5), code(8.5));
        // From behind the sphere on the left to in front of it on the right, coming out of it
        // left of its centre
        const float left = code(perspective ? 12.0 : 10.5), right = code(perspective ? 7.0 : 8.0);
        const std::vector<int> through = row(projection, &scene, left, right);
        const std::vector<int> before_plane = row(projection, &scene, code(7.0), code(7.0));
        bool hidden = true, over = true, emerging = true;
        int covered = 0, partly = 0, inside = 0, outside = 0;
        for (uint32_t x = FIRST; x <= LAST; x++) {
            const float coverage = nearest[4 * x + 1];
            covered += coverage == 1.f;
            partly += coverage > 0.f && coverage < 1.f;
            hidden &= std::abs(behind[x] - color.g * (1.f - coverage)) <= 1.f;
            over &= in_front[x] == color.g;
            // The line's code there, between its ends', and with it its distance as the disc's is
            // measured: skipped within a percent or two of the sphere's surface
            const double s = (x + 0.5 - 100.5) / 56.0;
            const double line_code = left + s * (right - left);
            const sf::Vector2<double> px(x + 0.5, ROW + 0.5);
            const double line_ratio = perspective
                                              ? std::hypot((px.x - 128.0) / 100.0,
                                                        (px.y - 96.0) / 100.0, 1.0)
                                                        / line_code
                                              : line_code;
            const std::optional<double> hit = Disc::hit(scene.discs[0], projection, px);
            const double disc_ratio =
                    hit ? perspective ? *hit / 10.0 : (*hit - 8.0) / 10.0 : 1e30;
            if (std::abs(line_ratio / disc_ratio - 1.0) > 0.015 && (coverage == 0.f || hit)) {
                const bool behind_it = line_ratio > disc_ratio;
                emerging &= std::abs(through[x] - color.g * (behind_it ? 1.f - coverage : 1.f))
                            <= 1.f;
                inside += behind_it && coverage == 1.f;
                outside += !behind_it && coverage == 1.f;
            }
        }
        CHECK(hidden && covered >= 16 && partly >= 1);
        CHECK(over);
        CHECK(emerging && inside >= 4 && outside >= 4);
        if (!perspective) {
            CHECK(std::all_of(before_plane.begin() + FIRST, before_plane.begin() + LAST + 1,
                    [&](int g) { return g == color.g; }));
        }
        // No discs in the frame: nothing hides the line, whatever its depth
        const std::vector<int> alone = row(projection, nullptr, code(15.0), code(15.0));
        CHECK(std::all_of(alone.begin() + FIRST, alone.begin() + LAST + 1,
                [&](int g) { return g == color.g; }));
        CHECK(renderer.disc_cover() == nullptr);
    }
}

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

// Block maxima of `counts` bodies, one block each
std::vector<Body> blocks_of(const std::vector<uint32_t>& counts) {
    const uint32_t per_row = SIZE.x / Constants::Graphics::EXPOSURE_BLOCK_PX;
    std::vector<Body> bodies;
    for (uint32_t k = 0; k < counts.size(); k++) {
        const uint32_t x = (k % per_row) * Constants::Graphics::EXPOSURE_BLOCK_PX + 3;
        const uint32_t y = (k / per_row) * Constants::Graphics::EXPOSURE_BLOCK_PX + 5;
        const auto stacked = stack(x, y, counts[k]);
        bodies.insert(bodies.end(), stacked.begin(), stacked.end());
    }
    return bodies;
}

void test_exposure(HdrRenderer& renderer, sf::RenderTexture& window) {
    using namespace Constants::Graphics;
    renderer.set_groups(std::vector{group(sf::Color::White)});
    // Log-uniform block maxima from 1 to ~1000 bodies
    std::mt19937 random(11);
    std::uniform_real_distribution<float> log2_count(0.f, 10.f);
    std::vector<uint32_t> counts(700);
    for (uint32_t& count : counts) {
        count = static_cast<uint32_t>(std::exp2(log2_count(random)));
    }
    std::vector<float> maxima(counts.begin(), counts.end());
    const float expected = ToneMath::quantile(maxima, AUTO_WHITE_QUANTILE);
    renderer.resize(SIZE);  // snaps
    renderer.draw(window, vertices(blocks_of(counts)), frame());
    const float measured = renderer.read_white_point();
    CHECK(std::abs(std::log2(measured / expected)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // Nothing visible: kept
    renderer.draw(window, vertices({}), frame());
    CHECK(renderer.read_white_point() == measured);
    // Followed in log space: halfway after ln 2 time constants
    HdrRenderer::Frame slow = frame();
    slow.frame_time_s = std::chrono::duration<double>(EXPOSURE_ADAPT_TIME).count() * std::log(2.0);
    std::vector<uint32_t> bright(counts.size(), 4000);
    renderer.draw(window, vertices(blocks_of(bright)), slow);
    const float halfway = std::sqrt(measured * 4000.f);
    const auto octaves = [](float a, float b) { return std::abs(std::log2(a / b)); };
    CHECK(octaves(renderer.read_white_point(), halfway) <= 0.5f / EXPOSURE_BINS_PER_OCTAVE);
    // A resize snaps to the measured value
    renderer.resize(SIZE);
    renderer.draw(window, vertices(blocks_of(bright)), slow);
    CHECK(octaves(renderer.read_white_point(), 4000.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // This frame's light, not the trails' (which still hold the bright blocks)
    HdrRenderer::Frame trails = slow;
    trails.trails_fade_s = 100.0;
    trails.frame_time_s = 10.0;  // the white point follows at once
    renderer.draw(window, vertices(blocks_of(bright)), trails);
    renderer.draw(window, vertices(stack(50, 50, 3)), trails);
    CHECK(octaves(renderer.read_white_point(), 3.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    renderer.set_groups(std::vector{group(sf::Color::White, 0.1f)});
    renderer.resize(SIZE);
    renderer.draw(window, vertices(stack(50, 50, 3)), frame());
    CHECK(octaves(renderer.read_white_point(), 0.3f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // Cued light far beyond a body's, a body 2^30 times as bright (its size cue)
    renderer.set_groups(std::vector{group(sf::Color::White)});
    renderer.resize(SIZE);
    renderer.draw(window, vertices({{.pos = {50.5f, 50.5f}, .size = Cue::size_code(30.f)}}),
            frame());
    CHECK(octaves(renderer.read_white_point(), std::exp2(30.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // A lit scene's stars aren't metered: the white point the light they give a body, 2^-20 of
    // a glowing body's
    const std::vector<Body> lit_scene{{.pos = {50.5f, 50.5f}, .size = Cue::size_code(10.f)},
            {.pos = {150.5f, 100.5f}, .size = Cue::size_code(-20.f)}};
    HdrRenderer::Frame unmetered = frame();
    unmetered.reflected = true;
    unmetered.unmetered_count = 1;
    unmetered.unmetered[0] = {50.5f, 50.5f, 3.f};
    renderer.resize(SIZE);
    renderer.draw(window, vertices(lit_scene), unmetered);
    CHECK(octaves(renderer.read_white_point(), std::exp2(-20.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    renderer.resize(SIZE);
    renderer.draw(window, vertices(lit_scene), frame());
    CHECK(octaves(renderer.read_white_point(), std::exp2(10.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // Kept in absolute terms: zoomed in, the gain 4 times as much (the frame's light a quarter in
    // absolute terms), the white point it had is a quarter of the frame's light, and it follows on
    // from there; a body far beyond the start gives a 64th, and sets it too
    HdrRenderer::Frame zoomed = frame();
    zoomed.frame_time_s = 1e-9;  // no following
    renderer.resize(SIZE);
    renderer.draw(window, vertices(stack(50, 50, 8)), zoomed);
    const float before_zoom = renderer.read_white_point();
    zoomed.exposure_gain = 4.0;
    renderer.draw(window, vertices(stack(50, 50, 8)), zoomed);
    CHECK(octaves(renderer.read_white_point(), before_zoom / 4.f) < 1e-3f);
    renderer.resize(SIZE);  // snaps
    renderer.draw(window, vertices({{.pos = {50.5f, 50.5f}, .size = Cue::size_code(-6.f)}}),
            zoomed);
    CHECK(octaves(renderer.read_white_point(), 1.f / 64.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // Zoomed in 2^15 times, the gain 2^30: bodies that far beyond the target give 2^-30 of a
    // body's light at it, far below what the bins held when they started at a fixed level, and
    // the white point is still theirs, 8 bodies' in absolute terms; from a snap, and carried
    // over from the same light at the gain 1
    const std::vector<Body> far_stack(8, Body{.pos = {50.5f, 50.5f}, .size = Cue::size_code(-30.f)});
    HdrRenderer::Frame far_in = frame();
    far_in.exposure_gain = std::exp2(30.0);
    renderer.resize(SIZE);
    renderer.draw(window, vertices(far_stack), far_in);
    CHECK(octaves(renderer.read_white_point(), 8.f * std::exp2(-30.f))
            <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    renderer.resize(SIZE);
    renderer.draw(window, vertices(stack(50, 50, 8)), frame());
    const float at_start = renderer.read_white_point();
    far_in.frame_time_s = 1e-9;  // no following
    renderer.draw(window, vertices(far_stack), far_in);
    CHECK(octaves(renderer.read_white_point(), at_start * std::exp2(-30.f)) < 1e-3f);
    far_in.frame_time_s = 10.0;  // followed at once
    renderer.draw(window, vertices(far_stack), far_in);
    CHECK(octaves(renderer.read_white_point(), 8.f * std::exp2(-30.f))
            <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // The bins move with the gain: measured in the very frame it changes, the light is still in
    // them (4 bodies, where the last white point's bins, left where they were, start 2^7 above)
    renderer.resize(SIZE);
    renderer.draw(window, vertices(stack(50, 50, 8)), frame());
    const std::vector<Body> fewer(4, Body{.pos = {50.5f, 50.5f}, .size = Cue::size_code(-30.f)});
    renderer.draw(window, vertices(fewer), far_in);
    CHECK(octaves(renderer.read_white_point(), 4.f * std::exp2(-30.f))
            <= 1.f / EXPOSURE_BINS_PER_OCTAVE);

    // A body's light is measured the same wherever it is on the pixels, also across a block's
    // edge (pixel 56): all of it, where its brightest pixel holds a quarter to all of it
    float lowest = std::numeric_limits<float>::infinity(), highest = 0.f;
    for (const sf::Vector2f offset : {sf::Vector2f(0.f, 0.f), sf::Vector2f(0.5f, 0.f),
                 sf::Vector2f(0.5f, 0.5f), sf::Vector2f(0.3f, 0.8f), sf::Vector2f(5.4f, 0.5f),
                 sf::Vector2f(5.5f, 5.5f)}) {
        renderer.resize(SIZE);
        renderer.draw(window, vertices({{.pos = sf::Vector2f(50.5f, 50.5f) + offset}}), frame());
        lowest = std::min(lowest, renderer.read_white_point());
        highest = std::max(highest, renderer.read_white_point());
    }
    CHECK(highest / lowest < 1.02f && octaves(highest, 1.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // A smooth field counts what its pixels hold: 3 bodies on every pixel, not the 12 of their
    // 2x2 windows
    std::vector<Body> smooth;
    for (uint32_t y = 0; y < SIZE.y; y++) {
        for (uint32_t x = 0; x < SIZE.x; x++) {
            const auto stacked = stack(x, y, 3);
            smooth.insert(smooth.end(), stacked.begin(), stacked.end());
        }
    }
    renderer.resize(SIZE);
    renderer.draw(window, vertices(smooth), frame());
    CHECK(octaves(renderer.read_white_point(), 3.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // Between the two, by how alone the brightest window is: a row of bodies of 64 times a body's
    // light across the window, one a pixel, whose windows hold two each and twice the mean of the
    // pixels around them, counts 4/3 of a window's mean (ToneMath::block_light()), not twice it
    std::vector<Body> row;
    for (uint32_t x = 0; x < SIZE.x; x++) {
        row.push_back({.pos = {x + 0.5f, 50.5f}, .size = Cue::size_code(6.f)});
    }
    renderer.resize(SIZE);
    renderer.draw(window, vertices(row), frame());
    CHECK(ToneMath::block_light(32.f, 16.f) < 43.f
            && octaves(renderer.read_white_point(), ToneMath::block_light(32.f, 16.f))
                       <= 1.f / EXPOSURE_BINS_PER_OCTAVE);

    // A lit scene's white point lets the brightest fiftieth of its blocks overexpose: with 3
    // blocks of 2^10 bodies among 200 of 4, it is the 4 bodies', where a scene of glowing bodies,
    // metered to its brightest thousandth, takes the 2^10
    std::vector<uint32_t> field(200, 4);
    field[17] = field[90] = field[151] = 1024;
    HdrRenderer::Frame lit_field = frame();
    lit_field.reflected = true;
    renderer.resize(SIZE);
    renderer.draw(window, vertices(blocks_of(field)), lit_field);
    CHECK(octaves(renderer.read_white_point(), 4.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    renderer.resize(SIZE);
    renderer.draw(window, vertices(blocks_of(field)), frame());
    CHECK(octaves(renderer.read_white_point(), 1024.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // 5 such blocks are more than a fiftieth: the lit scene's white point is theirs too
    field[3] = field[120] = 1024;
    renderer.resize(SIZE);
    renderer.draw(window, vertices(blocks_of(field)), lit_field);
    CHECK(octaves(renderer.read_white_point(), 1024.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);

    // Light that jumps beyond the bins without a snap: the white point goes to their end, half
    // their range a frame, the next frame's bins with it, and is there within a few frames.
    // Down 30 octaves (a lit scene's star no longer metered: frame 2), then up 50 (frame 3).
    const float half_octaves = EXPOSURE_HISTOGRAM_BINS / EXPOSURE_BINS_PER_OCTAVE / 2.f;
    HdrRenderer::Frame at_once = frame();
    at_once.frame_time_s = 10.0;
    HdrRenderer::Frame lit = unmetered;
    lit.frame_time_s = 10.0;
    renderer.resize(SIZE);
    renderer.draw(window, vertices(lit_scene), at_once);
    CHECK(octaves(renderer.read_white_point(), std::exp2(10.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    renderer.draw(window, vertices(lit_scene), lit);
    const float first_down = std::log2(renderer.read_white_point());
    CHECK(first_down >= 10.f - half_octaves && first_down <= 10.f - half_octaves + 0.25f);
    renderer.draw(window, vertices(lit_scene), lit);
    CHECK(octaves(renderer.read_white_point(), std::exp2(-20.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    const std::vector<Body> bright_body{{.pos = {150.5f, 100.5f}, .size = Cue::size_code(30.f)}};
    renderer.draw(window, vertices(bright_body), lit);
    const float first_up = std::log2(renderer.read_white_point());
    CHECK(first_up > 0.f && first_up <= -20.f + half_octaves + 0.01f);
    renderer.draw(window, vertices(bright_body), lit);
    renderer.draw(window, vertices(bright_body), lit);
    CHECK(octaves(renderer.read_white_point(), std::exp2(30.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // And from a snap, there in one frame from anywhere: 2^30 from 2^-20, and back
    renderer.draw(window, vertices(lit_scene), lit);
    renderer.draw(window, vertices(lit_scene), lit);
    renderer.draw(window, vertices(lit_scene), lit);
    CHECK(octaves(renderer.read_white_point(), std::exp2(-20.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    renderer.resize(SIZE);
    renderer.draw(window, vertices(bright_body), frame());
    CHECK(octaves(renderer.read_white_point(), std::exp2(30.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    renderer.resize(SIZE);
    renderer.draw(window, vertices(lit_scene), unmetered);
    CHECK(octaves(renderer.read_white_point(), std::exp2(-20.f)) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
    // Nothing visible from the start: a body a pixel, from which it follows what comes
    HdrRenderer fresh(SIZE);
    fresh.set_groups(std::vector{group(sf::Color::White)});
    fresh.draw(window, vertices({}), frame());
    CHECK(fresh.read_white_point() == 1.f);
    fresh.draw(window, vertices(stack(50, 50, 8)), at_once);
    CHECK(octaves(fresh.read_white_point(), 8.f) <= 1.f / EXPOSURE_BINS_PER_OCTAVE);
}

// The white point with bodies at their real size: up to that of the light on them alone, by the
// frame's share, where the points around them outnumber their blocks
void test_disc_exposure(HdrRenderer& renderer, sf::RenderTexture& window) {
    using namespace Constants::Graphics;
    renderer.set_groups(std::vector{group(sf::Color::White)});
    const Projection perspective = disc_projection();
    const Cue::Depth depth = Cue::depth(10.0, true);
    static const sf::VertexArray no_lines;
    const auto octaves = [](float a, float b) { return std::abs(std::log2(a / b)); };
    const float bin = 1.f / EXPOSURE_BINS_PER_OCTAVE;
    // A disc 6 px in radius off the window's centre (at (88, 80): coverage is looked up where its
    // light is), on four blocks, and a point in every other block but those around it, each 2^-20
    // of a body's light: 13 octaves below the disc's
    const auto scene = [&](uint8_t disc_size, float points_log2) {
        DiscScene discs;
        discs.add(perspective, depth, {-4.0, -1.6, 10.0}, 0.6, 0, false, disc_size);
        for (uint32_t y = 0; y < SIZE.y / EXPOSURE_BLOCK_PX; y++) {
            for (uint32_t x = 0; x < SIZE.x / EXPOSURE_BLOCK_PX; x++) {
                if (x < 9 || x > 12 || y < 8 || y > 11) {
                    discs.bodies.push_back({.pos = {x * EXPOSURE_BLOCK_PX + 3.5f,
                                                    y * EXPOSURE_BLOCK_PX + 5.5f},
                            .depth = depth.code(Projection::Vec(0.0, 0.0, 10.0)),
                            .size = Cue::size_code(points_log2)});
                }
            }
        }
        return discs;
    };
    const auto white = [&](const DiscScene& discs, float share, bool with_discs = true) {
        HdrRenderer::Frame lit = frame();
        lit.reflected = true;  // the brightest fiftieth may overexpose
        lit.disc_white_share = share;
        renderer.resize(SIZE);  // snaps
        if (with_discs) {
            renderer.draw(window, vertices(discs.bodies), lit, no_lines, discs.batch);
        }
        else {
            renderer.draw(window, vertices(discs.bodies), lit);
        }
        return renderer.read_white_point();
    };
    const DiscScene faint = scene(Cue::SIZE_NEUTRAL, -20.f);
    const auto per_px = static_cast<float>(faint.discs[0].light_per_px);
    const float points = std::exp2(-20.f);
    CHECK(faint.bodies.size() > 700 && per_px > 4096.f * points);
    // No share: the points', whose blocks outnumber the disc's fifty to one; all of it: the
    // disc's; half of it: halfway in log space
    CHECK(octaves(white(faint, 0.f), points) <= bin);
    CHECK(octaves(white(faint, 1.f), per_px) <= bin);
    CHECK(octaves(white(faint, 0.5f), std::sqrt(points * per_px)) <= bin);
    CHECK(octaves(white(faint, 0.25f), ToneMath::white_with_discs(points, per_px, 0.25f)) <= bin);
    // A point 64 times as bright as the disc's surface at its limb (pixel 94, where the disc
    // covers 1%): its block's brightest window touches the disc without being wholly on it, so
    // its light isn't the disc's
    DiscScene limb = faint;
    limb.bodies.push_back({.pos = {94.5f, 80.5f},
            .depth = depth.code(Projection::Vec(0.0, 0.0, 10.0)),
            .size = Cue::size_code(std::log2(64.f * per_px))});
    CHECK(octaves(white(limb, 1.f), per_px) <= bin);
    // Never down: points brighter than the disc keep theirs
    const DiscScene bright = scene(Cue::SIZE_NEUTRAL, 3.f);
    CHECK(octaves(white(bright, 1.f), 8.f) <= bin && octaves(white(bright, 0.f), 8.f) <= bin);
    // A disc without light (a black hole's) has no white point of its own
    const DiscScene dark = scene(Cue::SIZE_DARK, -20.f);
    CHECK(octaves(white(dark, 1.f), points) <= bin);
    // The disc alone: its own either way
    DiscScene only;
    only.add(perspective, depth, {-4.0, -1.6, 10.0}, 0.6);
    CHECK(octaves(white(only, 0.f), per_px) <= bin && octaves(white(only, 1.f), per_px) <= bin);
    // A small disc measured as its surface's light wherever it is on the pixels, or somewhat less
    // where no window of 2x2 holds all of it, and one that turns into its splat as the splat: a
    // step of the white point there dimmed or lit up the whole view
    const auto lone_white = [&](double radius_px, sf::Vector2f offset) {
        DiscScene lone;
        lone.add(perspective, depth, {0.1 * offset.x, 0.1 * offset.y, 10.0}, 0.1 * radius_px);
        renderer.resize(SIZE);
        renderer.draw(window, vertices(lone.bodies), frame(), no_lines, lone.batch);
        return renderer.read_white_point() / static_cast<float>(lone.discs[0].light_per_px);
    };
    for (const double radius_px : {0.505, 0.7, 1.0, 1.5, 3.0, 8.0}) {
        float lowest = std::numeric_limits<float>::infinity(), highest = 0.f;
        for (int k = 0; k < 9; k++) {
            const float white_px = lone_white(radius_px, {0.4f * (k % 3), 0.4f * (k / 3)});
            lowest = std::min(lowest, white_px);
            highest = std::max(highest, white_px);
        }
        CHECK(lowest > (radius_px < 0.6 || radius_px > 2.0 ? 0.9f : 0.6f)
                && highest < std::exp2(bin) + 1e-3f);
    }
    // Without discs drawn the share does nothing
    DiscScene none = faint;
    none.bodies.erase(none.bodies.begin());
    CHECK(octaves(white(none, 1.f, false), points) <= bin);
    // Followed like any white point: from the points' towards the disc's, halfway in log space
    // after ln 2 time constants
    HdrRenderer::Frame slow = frame();
    slow.reflected = true;
    renderer.resize(SIZE);
    renderer.draw(window, vertices(faint.bodies), slow, no_lines, faint.batch);
    const float before = renderer.read_white_point();
    slow.disc_white_share = 1.f;
    slow.frame_time_s = std::chrono::duration<double>(EXPOSURE_ADAPT_TIME).count() * std::log(2.0);
    renderer.draw(window, vertices(faint.bodies), slow, no_lines, faint.batch);
    CHECK(octaves(before, points) <= bin
            && octaves(renderer.read_white_point(), std::sqrt(points * per_px)) <= bin);
}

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

// Looking straight down at `look_at` (x right, y up the window) with `scale` px/m there and the
// view axis at the window's centre: in perspective from 1000 px of focal length away
Projection looking_down(Projection::Kind kind, Projection::Vec look_at, double scale,
        sf::Vector2u size) {
    const double distance = 1000.0 / scale;
    return {.kind = kind, .eye = look_at + Projection::Vec(0.0, 0.0, distance),
            .right = {1.0, 0.0, 0.0}, .down = {0.0, -1.0, 0.0}, .forward = {0.0, 0.0, -1.0},
            .scale = kind == Projection::Kind::PERSPECTIVE ? 1000.0 : scale,
            .axis_px = sf::Vector2<double>(size) / 2.0, .near_m = 1e-3 * distance,
            .reference_scale = scale};
}

// The grid's 8-bit brightness at each pixel of a view straight down at the plane, at `scale` px/m
// there, over `look_at`, by GridMath: lines at the world's multiples
std::vector<float> expected_grid(sf::Vector2u size, Projection::Vec look_at, double scale) {
    using namespace Constants::Graphics;
    const double unit_m = GridMath::unit_m(scale);
    const double coarsest_m =
            unit_m * std::pow(GRID_SPACING_FACTOR,
                             GRID_FINER_LEVELS + GRID_COARSER_LEVELS + GRID_LEVELS - 1);
    const auto units_per_px = static_cast<float>(1.0 / (unit_m * scale));
    const auto along = [&](double world_m) {
        return static_cast<float>(std::remainder(world_m, coarsest_m) / unit_m);
    };
    std::vector<float> expected;
    for (uint32_t j = 0; j < size.y; j++) {
        for (uint32_t i = 0; i < size.x; i++) {
            const sf::Vector2<double> offset_px(i + 0.5 - size.x / 2.0, j + 0.5 - size.y / 2.0);
            const float lit = std::max(
                    GridMath::lines(along(look_at.x + offset_px.x / scale), units_per_px),
                    GridMath::lines(along(look_at.y - offset_px.y / scale), units_per_px));
            expected.push_back(GRID_COLOR.a * lit);
        }
    }
    return expected;
}

// The reference grid in an 8-bit target: views straight down in either projection against
// GridMath pixel by pixel, over points off the origin, the whole window lit; orthographic
// showing the plane under a target off it, behind the eye too, where perspective shows nothing;
// perspective showing it farther than the target with coarser lines; the near plane; nothing
// edge-on; the plane wherever it is in view, whatever the camera's target (a target a thousandth
// of the eye's height ahead of it); fading towards the horizon by the sine of each pixel's line
// of sight, from above and from below, with nothing beyond it; an oblique orthographic view
// pixel by pixel, its lines across y farther apart than those across x; and in a turned view the
// line under the target on the window's vertical centre line
void test_grid() {
    using Kind = Projection::Kind;
    using Vec = Projection::Vec;
    using namespace Constants::Graphics;
    constexpr double DEG = std::numbers::pi / 180.0;
    const sf::Vector2u size(511, 127);  // the view axis at a pixel's centre
    sf::RenderTexture target;
    if (!target.resize(size)) {
        fmt::println("No render texture for the grid");
        CHECK(false);
        return;
    }
    Grid grid;
    const auto draw = [&](const Projection& projection) {
        target.clear(sf::Color::Black);
        grid.draw(target, projection);
        target.display();
        return target.getTexture().copyToImage();
    };
    const auto difference = [&](const sf::Image& image, const std::vector<float>& expected) {
        float largest = 0.f;
        for (uint32_t j = 0; j < size.y; j++) {
            for (uint32_t i = 0; i < size.x; i++) {
                const float shown = image.getPixel({i, j}).r;
                largest = std::max(largest, std::abs(shown - expected[j * size.x + i]));
            }
        }
        return largest;
    };
    const auto lit_pixels = [&](const sf::Image& image, uint32_t first_row, uint32_t end_row) {
        uint32_t lit = 0;
        for (uint32_t j = first_row; j < end_row; j++) {
            for (uint32_t i = 0; i < size.x; i++) {
                lit += image.getPixel({i, j}).r > 0;
            }
        }
        return lit;
    };
    const auto orbit_camera = [&](Kind kind, Vec look_at, double distance_m, double pitch_deg,
                                      double fov_deg) {
        return Camera({.kind = kind, .target = look_at, .distance_m = distance_m,
                              .yaw_rad = -90.0 * DEG, .pitch_rad = pitch_deg * DEG,
                              .fov_rad = fov_deg * DEG},
                sf::Vector2<double>(size));
    };
    const auto camera = [&](Kind kind, Vec look_at, double distance_m, double pitch_deg,
                                double fov_deg) {
        return orbit_camera(kind, look_at, distance_m, pitch_deg, fov_deg).projection();
    };

    // The finest level 64 m apart, 24 px: at a quarter weight, the next at three quarters
    const double scale = 0.375;
    for (const Vec look_at : {Vec(), Vec(1e3 + 100.0, -37.0, 0.0), Vec(3e12 + 21.0, -7e11, 0.0)}) {
        const std::vector<float> expected = expected_grid(size, look_at, scale);
        for (const Kind kind : {Kind::PERSPECTIVE, Kind::ORTHOGRAPHIC}) {
            CHECK(difference(draw(looking_down(kind, look_at, scale, size)), expected) <= 1.5f);
        }
        for (const double z : {5.0, -2e4}) {
            const Vec off_plane(look_at.x, look_at.y, z);
            const sf::Image image = draw(looking_down(Kind::ORTHOGRAPHIC, off_plane, scale, size));
            CHECK(difference(image, expected) <= 1.5f);
        }
    }
    const sf::Image on_target = draw(looking_down(Kind::ORTHOGRAPHIC, {}, scale, size));
    CHECK(on_target.getPixel({255, 63}).r == GRID_COLOR.a);
    CHECK(on_target.getPixel({255 - 24, 30}).r == GRID_COLOR.a / 4);
    // The coarsest lines' extra width: a pixel 1 px from one is lit by half of it
    const float extra_px = (GRID_FULL_WIDTH_PX - 1.f) / 2.f;
    CHECK(std::abs(on_target.getPixel({256, 30}).r - GRID_COLOR.a * extra_px) <= 1.f);
    // The whole window: the line y = 0, of the coarsest level, at full weight to both edges
    CHECK(on_target.getPixel({0, 63}).r == GRID_COLOR.a
            && on_target.getPixel({size.x - 1, 63}).r == GRID_COLOR.a);
    // In perspective, the plane 4 times as far as a target above it, and 4,000 times: lines by
    // their spacing there, a level and six levels coarser than at the target's distance
    const Vec above(1e3 + 100.0, -37.0, 3.0 * 1000.0 / scale);
    CHECK(difference(draw(looking_down(Kind::PERSPECTIVE, above, scale, size)),
                  expected_grid(size, above, scale / 4.0))
            <= 1.5f);
    const Vec high(1e3 + 100.0, -37.0, 3999.0 * 1000.0 / scale);
    CHECK(difference(draw(looking_down(Kind::PERSPECTIVE, high, scale, size)),
                  expected_grid(size, high, scale / 4000.0))
            <= 1.5f);
    // In perspective, nothing of the plane above the eye, nor nearer than the near plane: the eye
    // half the near depth above it, and twice
    const Vec under(0.0, 0.0, -2e4);
    CHECK(lit_pixels(draw(looking_down(Kind::PERSPECTIVE, under, scale, size)), 0, size.y) == 0);
    const double distance = 1000.0 / scale;
    const double near_m = looking_down(Kind::PERSPECTIVE, {}, scale, size).near_m;
    for (const double eye_height : {0.5 * near_m, 2.0 * near_m}) {
        const Vec look_at(0.0, 0.0, eye_height - distance);
        const uint32_t lit = lit_pixels(
                draw(looking_down(Kind::PERSPECTIVE, look_at, scale, size)), 0, size.y);
        CHECK(eye_height < near_m ? lit == 0 : lit > 0);
    }
    // Edge-on: the eye in the plane, and orthographic 2 degrees above it
    CHECK(lit_pixels(draw(camera(Kind::PERSPECTIVE, {}, 2000.0, 0.0, 60.0)), 0, size.y) == 0);
    CHECK(lit_pixels(draw(camera(Kind::ORTHOGRAPHIC, {}, 2000.0, 2.0, 60.0)), 0, size.y) == 0);

    // The plane wherever it is in view, whatever the camera's target: from 1 km above it, 30
    // degrees down, with the target 2 km away in the plane, 2 m ahead of the eye or 100 km
    // beyond the plane, the same picture, lit from the bottom row up to the horizon's fade
    const Camera orbit = orbit_camera(Kind::PERSPECTIVE, {}, 2000.0, 30.0, 60.0);
    const sf::Image from_orbit = draw(orbit.projection());
    CHECK(lit_pixels(from_orbit, size.y - 1, size.y) > 10
            && lit_pixels(from_orbit, 20, 21) > 10);
    for (const double factor : {1e-3, 50.0}) {
        Camera flown = orbit;
        CHECK(flown.scale_distance(factor));
        const sf::Image from_flight = draw(flown.projection());
        uint32_t differing = 0;
        for (uint32_t j = 0; j < size.y; j++) {
            for (uint32_t i = 0; i < size.x; i++) {
                differing += std::abs(from_flight.getPixel({i, j}).r - from_orbit.getPixel({i, j}).r)
                             > 1;
            }
        }
        CHECK(differing == 0);
    }

    // Towards the horizon: on the window's centre column, the line x = 0 under the eye, every
    // pixel at the fade of the sine of its line of sight's angle to the plane, and nothing
    // beyond the horizon; from above the plane and from below it
    const double focal = size.y / 2.0 / std::tan(30.0 * DEG);
    for (const double pitch : {45.0, 12.0, -12.0}) {
        const Projection projection = camera(Kind::PERSPECTIVE, {}, 2000.0, pitch, 60.0);
        const sf::Image image = draw(projection);
        float largest = 0.f;
        uint32_t rows_lit = 0, rows_fading = 0;
        for (uint32_t j = 0; j < size.y; j++) {
            const Vec ray = projection.forward + (j + 0.5 - size.y / 2.0) / focal * projection.down;
            // Towards the plane: down from above it, up from below
            const bool meets = ray.z * projection.eye_position().z < 0.0;
            const float fade = meets ? GridMath::edge_on_fade(static_cast<float>(
                                               std::abs(ray.z) / ray.length()))
                                     : 0.f;
            largest = std::max(largest, std::abs(image.getPixel({255, j}).r - GRID_COLOR.a * fade));
            rows_lit += fade == 1.f;
            rows_fading += fade > 0.f && fade < 1.f;
            if (!meets) {
                CHECK(lit_pixels(image, j, j + 1) == 0);
            }
        }
        CHECK(largest <= 1.5f);
        CHECK(rows_lit > 20 && (pitch == 45.0 || rows_fading > 10));
    }
    // 10 degrees above the plane with a field of view of 120 degrees: clipped behind the eye, the
    // horizon 6.5 px above the centre
    const sf::Image low = draw(camera(Kind::PERSPECTIVE, {}, 100.0, 10.0, 120.0));
    CHECK(lit_pixels(low, 0, 55) == 0 && lit_pixels(low, 64, size.y) > 200);

    // Orthographic from 30 degrees above the plane: pixel by pixel, the lines across y half as
    // far apart on screen as those across x, so a level coarser
    const Vec look_at(1e3 + 100.0, -37.0, 0.0);
    const Projection oblique = camera(Kind::ORTHOGRAPHIC, look_at, focal / scale, 30.0, 60.0);
    CHECK_NEAR(oblique.scale, scale, 1e-12);
    const double unit_m = GridMath::unit_m(scale);
    const double coarsest_m =
            unit_m * std::pow(GRID_SPACING_FACTOR,
                             GRID_FINER_LEVELS + GRID_COARSER_LEVELS + GRID_LEVELS - 1);
    std::vector<float> expected;
    for (uint32_t j = 0; j < size.y; j++) {
        for (uint32_t i = 0; i < size.x; i++) {
            const Vec on_axis = oblique.eye_position()
                                + (i + 0.5 - size.x / 2.0) / scale * oblique.right
                                + (j + 0.5 - size.y / 2.0) / scale * oblique.down;
            const Vec on_plane = on_axis - on_axis.z / oblique.forward.z * oblique.forward;
            const float lit = std::max(
                    GridMath::lines(static_cast<float>(
                                            std::remainder(on_plane.x, coarsest_m) / unit_m),
                            static_cast<float>(1.0 / (unit_m * scale))),
                    GridMath::lines(static_cast<float>(
                                            std::remainder(on_plane.y, coarsest_m) / unit_m),
                            static_cast<float>(1.0 / (unit_m * scale * 0.5))));
            expected.push_back(GRID_COLOR.a * lit);
        }
    }
    const sf::Image from_side = draw(oblique);
    CHECK(difference(from_side, expected) <= 1.5f);
    CHECK(lit_pixels(from_side, 0, size.y) > 2000);

    // 45 degrees above the plane from the -y side: the line x = 0 is at the centre column, where
    // the coarsest lines cross under the target
    const sf::Image turned = draw(camera(Kind::PERSPECTIVE, {}, 2000.0, 45.0, 60.0));
    CHECK(std::abs(turned.getPixel({255, 63}).r - GRID_COLOR.a) <= 1);
    uint32_t rows = 0;
    bool centred = true;
    for (uint32_t j = 0; j < size.y; j++) {
        const uint8_t centre = turned.getPixel({255, j}).r;
        if (centre > 4) {
            rows++;
            for (uint32_t i = 245; i <= 265; i++) {
                centred &= turned.getPixel({i, j}).r <= centre;
            }
        }
    }
    CHECK(centred && rows > 60);
}

// The grid behind the frame's discs, from straight above the plane in both projections: a dark
// sphere between the eye and the plane hides it by as much as it covers each pixel; one beyond the
// plane hides nothing of it; and of one that the plane cuts, the cap above the plane hides it,
// while the plane shows in front of the rest of its disc
void test_grid_behind_discs(HdrRenderer& renderer, sf::RenderTexture& window) {
    using Kind = Projection::Kind;
    using Vec = Projection::Vec;
    renderer.set_groups(std::vector{group(sf::Color::White)});
    HdrRenderer::Frame plain = frame(ColorMode::WHITE);
    plain.locked_white = 1.f;
    static const sf::VertexArray no_lines;
    Grid grid;
    const auto image = [&](const Projection& projection, const sf::Texture* cover,
                               const Cue::Depth& depth) {
        window.clear(sf::Color::Black);
        grid.draw(window, projection, cover, depth);
        window.display();
        return window.getTexture().copyToImage();
    };
    for (const Kind kind : {Kind::PERSPECTIVE, Kind::ORTHOGRAPHIC}) {
        const bool perspective = kind == Kind::PERSPECTIVE;
        // 10 m above the plane, looking down: 10 px/m on it, its lines 4 m apart crossing under
        // the window's centre
        const Projection projection{.kind = kind, .eye = {0.0, 0.0, 10.0},
                .right = {1.0, 0.0, 0.0}, .down = {0.0, -1.0, 0.0}, .forward = {0.0, 0.0, -1.0},
                .scale = perspective ? 100.0 : 10.0, .axis_px = {SIZE.x / 2.0, SIZE.y / 2.0},
                .near_m = 0.01, .reference_scale = 10.0};
        const sf::Image open = image(projection, nullptr, {});
        // A sphere of 1 m at the height `z` over the plane's origin, its depth codes as the frame
        // gives them (orthographic: from two radii in front of it), and the grid behind it
        struct Shown {
            sf::Image grid;
            std::vector<float> nearest;
        };
        const auto behind_sphere = [&](double z) {
            const Cue::Depth depth = perspective ? Cue::depth(10.0, true)
                                                 : Cue::orthographic_depth(10.0, 10.0 - z - 2.0);
            DiscScene scene;
            scene.add(projection, depth, Vec(0.0, 0.0, 10.0 - z), 1.0, 0, false, Cue::SIZE_DARK);
            renderer.render(vertices(scene.bodies), plain, no_lines, scene.batch);
            CHECK(renderer.disc_cover() != nullptr);
            Shown shown{image(projection, renderer.disc_cover(), depth), {}};
            shown.nearest = renderer.read_nearest_discs({{0, 0}, sf::Vector2i(SIZE)});
            return shown;
        };
        const Shown above = behind_sphere(5.0), below = behind_sphere(-5.0),
                    cut = behind_sphere(-0.6);
        bool hides = true, shows = true, cap = true;
        int hidden_lines = 0, shown_lines = 0, cap_lines = 0, rim_lines = 0;
        for (uint32_t y = 0; y < SIZE.y; y++) {
            for (uint32_t x = 0; x < SIZE.x; x++) {
                const float lit = open.getPixel({x, y}).r;
                const size_t k = 4 * (y * SIZE.x + x) + 1;
                // Above the plane: hidden by its coverage
                const float coverage = above.nearest[k];
                hides &= std::abs(above.grid.getPixel({x, y}).r - lit * (1.f - coverage)) <= 1.f;
                hidden_lines += coverage == 1.f && lit > 20.f;
                // Below it: as without it
                shows &= below.grid.getPixel({x, y}).r == lit;
                shown_lines += below.nearest[k] == 1.f && lit > 20.f;
                // Cut by it 0.6 m above its centre, in a circle of 0.8 m: 8 px on screen
                const double rho = std::hypot(x + 0.5 - SIZE.x / 2.0, y + 0.5 - SIZE.y / 2.0);
                if (cut.nearest[k] == 1.f && rho < 7.5) {
                    cap &= cut.grid.getPixel({x, y}).r == 0;
                    cap_lines += lit > 20.f;
                }
                else if (cut.nearest[k] == 1.f && rho > 8.5) {
                    cap &= cut.grid.getPixel({x, y}).r == lit;
                    rim_lines += lit > 20.f;
                }
            }
        }
        CHECK(hides && hidden_lines > 40);
        CHECK(shows && shown_lines > 10);
        CHECK(cap && cap_lines > 10 && rim_lines >= 2);
    }
}
}  // namespace


int main() {
    Log::verbosity = Log::Verbosity::WARNING;
    if (!std::getenv("DISPLAY") && !std::getenv("WAYLAND_DISPLAY")) {
        fmt::println("Skipped: no display (neither DISPLAY nor WAYLAND_DISPLAY is set)");
        return 77;
    }
    sf::Context context;
    if (!context.setActive(true)) {
        fmt::println("Skipped: no OpenGL context");
        return 77;
    }
    std::optional<HdrRenderer> renderer;
    sf::RenderTexture window;
    try {
        renderer.emplace(SIZE);
    }
    catch (const std::runtime_error& e) {
        fmt::println("Skipped: {}", e.what());
        return 77;
    }
    if (!window.resize(SIZE)) {
        fmt::println("Skipped: no render texture");
        return 77;
    }
    fmt::println("OpenGL {}.{}: {}", context.getSettings().majorVersion,
            context.getSettings().minorVersion,
            reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
    test_float_targets(*renderer, window);
    test_deposits(*renderer, window);
    test_trails(*renderer, window);
    test_segments(*renderer, window);
    test_world_trails(*renderer, window);
    test_cues(*renderer, window);
    test_discs(*renderer, window);
    test_lines(*renderer, window);
    test_full_world_trails(*renderer, window);
    test_sized_with_trails(*renderer, window);
    test_shadows(*renderer, window);
    test_color_modes(*renderer, window);
    test_bloom(*renderer, window);
    test_exposure(*renderer, window);
    test_disc_exposure(*renderer, window);
    test_tonemap(*renderer, window);
    test_grid();
    test_grid_behind_discs(*renderer, window);
    return Check::result();
}
