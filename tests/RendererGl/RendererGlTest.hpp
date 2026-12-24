#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

#include "Camera/Projection.hpp"
#include "Render/BodyVertex.hpp"
#include "Render/Colors.hpp"
#include "Render/Cue.hpp"
#include "Render/Disc.hpp"
#include "Render/HdrRenderer.hpp"
#include "Render/RenderGroups.hpp"
#include "Run.hpp"

using ColorMode = Config::Graphics::ColorMode;


inline constexpr sf::Vector2u SIZE(256, 192);  // not a multiple of the exposure blocks' 8 px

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

inline sf::VertexArray vertices(const std::vector<Body>& bodies) {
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
inline void append_world_line(sf::VertexArray& lines, sf::Vector2f from, sf::Vector2f to,
        float age_s, uint8_t group = 0, bool highlight = false,
        uint16_t depth = Cue::DEPTH_NEUTRAL, uint8_t size = Cue::SIZE_NEUTRAL,
        float half_width = 0.5f, float light = 1.f) {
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
inline std::vector<Body> stack(uint32_t x, uint32_t y, uint32_t count, uint8_t group = 0) {
    return std::vector<Body>(count, Body{.pos = {x + 0.5f, y + 0.5f}, .group = group});
}

inline HdrRenderer::Frame frame(ColorMode mode = ColorMode::GROUPS) {
    return {.color_mode = mode, .body_diameter_px = 1, .trails_fade_s = 0.0, .paused = false,
            .frame_time_s = 0.01, .velocity_scale = 1.f, .exposure_ev = 0.0,
            .locked_white = std::nullopt, .stretch = 1.f, .bloom = false};
}

inline RenderGroup group(sf::Color color, float brightness = 1.f, bool visible = true) {
    return {.name = "", .count = 1, .color = color, .brightness = brightness, .visible = visible,
            .in_legend = true};
}

// A pixel of the HDR image the last frame showed
inline sf::Vector3f pixel(HdrRenderer& renderer, uint32_t x, uint32_t y) {
    const std::vector<float> rgba =
            renderer.read_image({{static_cast<int>(x), static_cast<int>(y)}, {1, 1}});
    return {rgba[0], rgba[1], rgba[2]};
}

// A pixel's alpha in the HDR image the last frame showed
inline float alpha(HdrRenderer& renderer, uint32_t x, uint32_t y) {
    return renderer.read_image({{static_cast<int>(x), static_cast<int>(y)}, {1, 1}})[3];
}

// A pixel of the last frame's world trails: their light as shown, and alpha
inline sf::Vector3f world_pixel(HdrRenderer& renderer, uint32_t x, uint32_t y) {
    const std::vector<float> rgba =
            renderer.read_world_trails({{static_cast<int>(x), static_cast<int>(y)}, {1, 1}});
    return {rgba[0], rgba[1], rgba[2]};
}

inline float world_alpha(HdrRenderer& renderer, uint32_t x, uint32_t y) {
    return renderer.read_world_trails({{static_cast<int>(x), static_cast<int>(y)}, {1, 1}})[3];
}

// The image's luminance summed over a square around (x, y)
inline float luminance_around(HdrRenderer& renderer, uint32_t x, uint32_t y, int radius) {
    const std::vector<float> rgba = renderer.read_image({{static_cast<int>(x) - radius,
            static_cast<int>(y) - radius}, {2 * radius + 1, 2 * radius + 1}});
    float sum = 0.f;
    for (size_t k = 0; k < rgba.size(); k += 4) {
        sum += Colors::luminance({rgba[k], rgba[k + 1], rgba[k + 2]});
    }
    return sum;
}

inline bool near(sf::Vector3f a, sf::Vector3f b, float relative) {
    const float scale = std::max({std::abs(b.x), std::abs(b.y), std::abs(b.z), 1e-6f});
    return std::abs(a.x - b.x) <= relative * scale && std::abs(a.y - b.y) <= relative * scale
           && std::abs(a.z - b.z) <= relative * scale;
}

// A view from the origin down +z, x right and y down, its axis at the window's centre: perspective
// at a focal length of 100 px, or orthographic at 10 px/m; the target 10 m away
inline Projection disc_projection(Projection::Kind kind = Projection::Kind::PERSPECTIVE) {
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

// The tests of the renderer's passes, each in the file of its pass, read back from the renderer's
// buffers and from `window`: RendererGlTest.cpp runs them on one renderer of SIZE
namespace Tests {
void bloom_pass(HdrRenderer& renderer, sf::RenderTexture& window);
void disc_pass(HdrRenderer& renderer, sf::RenderTexture& window);
void exposure_pass(HdrRenderer& renderer, sf::RenderTexture& window);
void float_target(HdrRenderer& renderer, sf::RenderTexture& window);
void grid(HdrRenderer& renderer, sf::RenderTexture& window);
void hdr_renderer(HdrRenderer& renderer, sf::RenderTexture& window);
void light_shader(HdrRenderer& renderer, sf::RenderTexture& window);
void line_pass(HdrRenderer& renderer, sf::RenderTexture& window);
void phosphor_pass(HdrRenderer& renderer, sf::RenderTexture& window);
void tonemap_pass(HdrRenderer& renderer, sf::RenderTexture& window);
void world_trail_pass(HdrRenderer& renderer, sf::RenderTexture& window);
}  // namespace Tests
