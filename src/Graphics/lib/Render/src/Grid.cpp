#include "Render/Grid.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include "Constants/Constants.hpp"
#include "fmt/format.h"


namespace {
// The disc's bounding square, in its radii from its centre in the plane z = 0, through the camera:
// camera coordinates, then clip coordinates whose w is the depth in perspective, so that the GPU
// clips the square at the near plane and interpolates the positions in the plane
// perspective-correctly
constexpr std::string_view grid_vertex_shader = R"glsl(
uniform bool perspective;
uniform vec3 eye;          // from the disc's centre, in its radii
uniform vec3 right;
uniform vec3 down;
uniform vec3 forward;
uniform float scale;       // perspective: the focal length (px); orthographic: px per radius
uniform vec2 axis_px;      // where the view axis meets the window
uniform vec2 target_size;  // pixels
uniform float near_depth;  // perspective: in radii
out vec2 plane;            // from the disc's centre, in its radii

void main() {
    plane = gl_Vertex.xy;
    vec3 offset = vec3(plane, 0.0) - eye;
    vec3 camera = vec3(dot(offset, right), dot(offset, down), dot(offset, forward));
    float w = perspective ? camera.z : 1.0;
    vec2 window = axis_px * w + scale * camera.xy;  // the window position, times w
    gl_Position = vec4(2.0 * window.x / target_size.x - w, w - 2.0 * window.y / target_size.y,
            perspective ? camera.z - 2.0 * near_depth : 0.0, w);
}
)glsl";
// A pixel's lines across x and across y, faded at the disc's rim and as the view turns edge-on
constexpr std::string_view grid_fragment_shader = R"glsl(
uniform vec2 centre;      // the disc's centre from the grid's origin, in units
uniform float radius;     // the disc's radius in units
uniform bool perspective;
uniform vec3 eye;         // from the disc's centre, in its radii
uniform float view_sine;  // orthographic: the sine of the view's angle to the plane
uniform vec4 color;
in vec2 plane;

// GridMath::lines(). With u the level whose lines would be MIN_SPACING_PX apart here, level k's
// are FACTOR^(k - u) times that apart, at a weight of (k - u) LOG2_FACTOR / LOG2_FULL_OVER_MIN:
// a logarithm a pixel, not a level, and no divisions (an integrated GPU's grid took 0.87 ms at
// 1600x900 with them). A line w px wide covers a pixel up to (w + 1) / 2 px from it.
float lines(float p, float units_per_px) {
    float u = log2(MIN_SPACING_PX * units_per_px) / LOG2_FACTOR;
    float level = clamp(floor(u) + 1.0, -float(LEVEL_SPAN), float(LEVEL_SPAN));
    float per_unit = exp2(-level * LOG2_FACTOR);  // lines per unit
    float spacing_px = MIN_SPACING_PX * exp2((level - u) * LOG2_FACTOR);
    float lit = 0.0;
    for (int k = 0; k < LEVELS; k++) {
        float weight = clamp((level + float(k) - u) * LOG2_FACTOR / LOG2_FULL_OVER_MIN, 0.0, 1.0);
        float reach = 1.0 + HALF_WIDENING_PX * clamp(2.0 * weight - 1.0, 0.0, 1.0);
        float coverage =
                clamp(reach - abs(fract(p * per_unit + 0.5) - 0.5) * spacing_px, 0.0, 1.0);
        lit = max(lit, weight * coverage);
        per_unit *= 1.0 / FACTOR;
        spacing_px *= FACTOR;
    }
    return lit;
}

void main() {
    // From the grid's origin, a multiple of the coarsest spacing drawn, so that every level's
    // lines are at the multiples of its spacing
    vec2 p = centre + plane * radius;
    // Units per pixel across the lines of constant x, and across those of constant y
    vec2 per_px = max(vec2(length(vec2(dFdx(p.x), dFdy(p.x))), length(vec2(dFdx(p.y), dFdy(p.y)))),
            vec2(1e-30));
    float sine = perspective ? abs(eye.z) / length(vec3(plane, 0.0) - eye) : view_sine;
    float fade = (1.0 - smoothstep(FADE_START, 1.0, length(plane)))
            * smoothstep(EDGE_ON_MIN, EDGE_ON_FULL, sine);
    if (fade == 0.0) {  // beyond the disc's rim, or edge-on
        discard;
    }
    float lit = max(lines(p.x, per_px.x), lines(p.y, per_px.y));
    gl_FragColor = vec4(color.rgb, color.a * lit * fade);
}
)glsl";

// A shader's source: GLSL 1.50 with the compatibility profile's built-ins, which SFML's drawing
// feeds, the constants it shares with Constants.hpp, then `body`
std::string shader_source(std::string_view body) {
    using namespace Constants::Graphics;
    return fmt::format("#version 150 compatibility\n"
                       "#define FACTOR {:.6f}\n"
                       "#define LOG2_FACTOR {:.9f}\n"
                       "#define MIN_SPACING_PX {:.6f}\n"
                       "#define LOG2_FULL_OVER_MIN {:.9f}\n"
                       "#define LEVELS {}\n"
                       "#define LEVEL_SPAN {}\n"
                       "#define HALF_WIDENING_PX {:.6f}\n"
                       "#define FADE_START {:.6f}\n"
                       "#define EDGE_ON_MIN {:.6f}\n"
                       "#define EDGE_ON_FULL {:.6f}\n",
                   GRID_SPACING_FACTOR, std::log2(GRID_SPACING_FACTOR), GRID_MIN_SPACING_PX,
                   std::log2(GRID_FULL_SPACING_PX / GRID_MIN_SPACING_PX), GRID_LEVELS,
                   GRID_LEVEL_SPAN, (GRID_FULL_WIDTH_PX - 1.f) / 2.f, GRID_FADE_START,
                   GRID_EDGE_ON_SINES.first, GRID_EDGE_ON_SINES.second)
           + std::string(body);
}

// GLSL's smoothstep()
float smoothstep(float edge0, float edge1, float x) {
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
}  // namespace


double GridMath::centre_scale(const Projection& projection, Projection::Vec look_at) {
    if (projection.kind == Projection::Kind::ORTHOGRAPHIC) {
        return projection.reference_scale;
    }
    const Projection::Vec target = projection.to_camera(look_at);
    const Projection::Vec centre = projection.to_camera({look_at.x, look_at.y, 0.0});
    return projection.reference_scale * std::sqrt(target.dot(target))
           / std::max(std::sqrt(centre.dot(centre)), projection.near_m);
}

int GridMath::finest_level(double unit_px) {
    using namespace Constants::Graphics;
    return static_cast<int>(std::floor(
                   std::log(GRID_MIN_SPACING_PX / unit_px) / std::log(GRID_SPACING_FACTOR)))
           + 1;
}

int GridMath::full_level(double unit_px) {
    using namespace Constants::Graphics;
    return static_cast<int>(std::ceil(
            std::log(GRID_FULL_SPACING_PX / unit_px) / std::log(GRID_SPACING_FACTOR)));
}

float GridMath::line_weight(float spacing_px) {
    using namespace Constants::Graphics;
    return std::clamp(std::log2(spacing_px / GRID_MIN_SPACING_PX)
                              / std::log2(GRID_FULL_SPACING_PX / GRID_MIN_SPACING_PX),
            0.f, 1.f);
}

float GridMath::line_width(float weight) {
    const float widening = std::clamp(2.f * weight - 1.f, 0.f, 1.f);
    return 1.f + (Constants::Graphics::GRID_FULL_WIDTH_PX - 1.f) * widening;
}

float GridMath::lines(float p, float units_per_px) {
    using namespace Constants::Graphics;
    const int level =
            std::clamp(finest_level(1.0 / units_per_px), -GRID_LEVEL_SPAN, GRID_LEVEL_SPAN);
    auto spacing = static_cast<float>(std::pow(GRID_SPACING_FACTOR, level));
    float lit = 0.f;
    for (int k = 0; k < GRID_LEVELS; k++) {
        const float spacing_px = spacing / units_per_px;
        const float weight = line_weight(spacing_px);
        const float x = p / spacing + 0.5f;
        const float distance_px = std::abs(x - std::floor(x) - 0.5f) * spacing_px;
        const float coverage = std::clamp((line_width(weight) + 1.f) / 2.f - distance_px, 0.f, 1.f);
        lit = std::max(lit, weight * coverage);
        spacing *= static_cast<float>(GRID_SPACING_FACTOR);
    }
    return lit;
}

float GridMath::radial_fade(float r) {
    return 1.f - smoothstep(Constants::Graphics::GRID_FADE_START, 1.f, r);
}

float GridMath::edge_on_fade(float sine) {
    using Constants::Graphics::GRID_EDGE_ON_SINES;
    return smoothstep(GRID_EDGE_ON_SINES.first, GRID_EDGE_ON_SINES.second, sine);
}


Grid::Grid() : square(sf::PrimitiveType::TriangleStrip, 4) {
    if (!shader.loadFromMemory(shader_source(grid_vertex_shader),
                shader_source(grid_fragment_shader))) {
        throw std::runtime_error("Failed to load the grid's shader");
    }
    square[0].position = {-1.f, -1.f};
    square[1].position = {1.f, -1.f};
    square[2].position = {-1.f, 1.f};
    square[3].position = {1.f, 1.f};
    shader.setUniform("color", sf::Glsl::Vec4(Constants::Graphics::GRID_COLOR));
}

void Grid::draw(sf::RenderTarget& target, const Projection& projection, Projection::Vec look_at) {
    using namespace Constants::Graphics;
    using Vec = Projection::Vec;
    const sf::Vector2f size(target.getSize());
    if (size.y == 0.f) {  // a window without height, whose camera has no scale
        return;
    }
    // In the plane z = 0 under the target, GRID_RADIUS half window heights wide at its scale
    const Vec centre(look_at.x, look_at.y, 0.0);
    const double centre_scale = GridMath::centre_scale(projection, look_at);
    const double radius_m = GRID_RADIUS * size.y / 2.0 / centre_scale;
    // The shader's unit, and its origin: the multiple of the coarsest spacing it may draw nearest
    // to the centre (std::remainder() is exact), so that its positions stay small
    const double unit_m = std::pow(GRID_SPACING_FACTOR, GridMath::finest_level(centre_scale));
    const double coarsest_m =
            unit_m * std::pow(GRID_SPACING_FACTOR, GRID_LEVEL_SPAN + GRID_LEVELS - 1);
    shader.setUniform("centre",
            sf::Glsl::Vec2(static_cast<float>(std::remainder(centre.x, coarsest_m) / unit_m),
                    static_cast<float>(std::remainder(centre.y, coarsest_m) / unit_m)));
    shader.setUniform("radius", static_cast<float>(radius_m / unit_m));
    const bool perspective = projection.kind == Projection::Kind::PERSPECTIVE;
    const auto vec3 = [](Vec v) { return sf::Glsl::Vec3(sf::Vector3f(v)); };
    shader.setUniform("perspective", perspective);
    shader.setUniform("eye", vec3(((projection.origin - centre) + projection.eye) / radius_m));
    shader.setUniform("right", vec3(projection.right));
    shader.setUniform("down", vec3(projection.down));
    shader.setUniform("forward", vec3(projection.forward));
    shader.setUniform("scale", static_cast<float>(perspective ? projection.scale
                                                              : projection.scale * radius_m));
    shader.setUniform("axis_px", sf::Glsl::Vec2(sf::Vector2f(projection.axis_px)));
    shader.setUniform("target_size", sf::Glsl::Vec2(size));
    shader.setUniform("near_depth", static_cast<float>(projection.near_m / radius_m));
    shader.setUniform("view_sine", static_cast<float>(std::abs(projection.forward.z)));
    sf::RenderStates states(sf::BlendAlpha);
    states.shader = &shader;
    target.draw(square, states);
}
