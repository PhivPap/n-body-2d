#include "Render/Grid.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include "Constants/Constants.hpp"
#include "fmt/format.h"


namespace {
// A pixel's finest level is one of the levels 0 to this
constexpr int LEVEL_SPAN =
        Constants::Graphics::GRID_FINER_LEVELS + Constants::Graphics::GRID_COARSER_LEVELS;

// The square of the plane z = 0 that may show, in its radii from its centre, through the camera:
// camera coordinates, then clip coordinates whose w is the depth in perspective, so that the GPU
// clips the square at the near plane and interpolates the positions in the plane
// perspective-correctly
constexpr std::string_view grid_vertex_shader = R"glsl(
uniform bool perspective;
uniform vec3 eye;          // from the square's centre, in its radii
uniform vec3 right;
uniform vec3 down;
uniform vec3 forward;
uniform float scale;       // perspective: the focal length (px); orthographic: px per radius
uniform vec2 axis_px;      // where the view axis meets the window
uniform vec2 target_size;  // pixels
uniform float near_depth;  // perspective: in radii
out vec2 plane;            // from the square's centre, in its radii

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
// A pixel's lines across x and across y, faded where the plane is seen edge-on. With DISCS, the
// plane behind the nearest disc of a pixel is hidden by as much as the disc covers the pixel: its
// depth there as the discs' are measured (Cue.hpp), in perspective its distance from the eye over
// d_t, in orthographic its depth behind the discs' front plane over d_t, in front of which
// nothing is hidden.
constexpr std::string_view grid_fragment_shader = R"glsl(
uniform vec2 centre;      // the square's centre from the grid's origin, in units
uniform float radius;     // the square's radius in units
uniform bool perspective;
uniform vec3 eye;         // from the square's centre, in its radii
uniform float view_sine;  // orthographic: the sine of the view's angle to the plane
uniform vec4 color;
#ifdef DISCS
uniform sampler2D nearest;  // the nearest disc: its depth, coverage and index
uniform vec3 forward;
uniform vec2 depth_scale;   // the square's radius, and the discs' front plane's depth, over d_t
#endif
in vec2 plane;

// GridMath::lines(). With u the level whose lines would be MIN_SPACING_PX apart here, level k's
// are FACTOR^(k - u) times that apart, at a weight of (k - u) LOG2_FACTOR / LOG2_FULL_OVER_MIN:
// a logarithm a pixel, not a level, and no divisions (an integrated GPU's grid took 0.87 ms at
// 1600x900 with them). A line w px wide covers a pixel up to (w + 1) / 2 px from it.
float lines(float p, float units_per_px) {
    float u = log2(MIN_SPACING_PX * units_per_px) / LOG2_FACTOR;
    float level = clamp(floor(u) + 1.0, 0.0, float(LEVEL_SPAN));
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
    float fade = smoothstep(EDGE_ON_MIN, EDGE_ON_FULL, sine);
    if (fade == 0.0) {  // edge-on
        discard;
    }
    float lit = max(lines(p.x, per_px.x), lines(p.y, per_px.y));
    float alpha = color.a * lit * fade;
#ifdef DISCS
    vec4 front = texelFetch(nearest, ivec2(gl_FragCoord.xy), 0);
    if (front.g > 0.0) {
        vec3 offset = vec3(plane, 0.0) - eye;
        float ratio = perspective ? length(offset) * depth_scale.x
                                  : dot(offset, forward) * depth_scale.x - depth_scale.y;
        if (ratio > 0.0 && 2.0 * log2(ratio) > front.r) {
            alpha *= 1.0 - front.g;
        }
    }
#endif
    gl_FragColor = vec4(color.rgb, alpha);
}
)glsl";

// A shader's source: GLSL 1.50 with the compatibility profile's built-ins, which SFML's drawing
// feeds, the constants it shares with Constants.hpp, `defines`, then `body`
std::string shader_source(std::string_view body, std::string_view defines = "") {
    using namespace Constants::Graphics;
    return fmt::format("#version 150 compatibility\n"
                       "#define FACTOR {:.6f}\n"
                       "#define LOG2_FACTOR {:.9f}\n"
                       "#define MIN_SPACING_PX {:.6f}\n"
                       "#define LOG2_FULL_OVER_MIN {:.9f}\n"
                       "#define LEVELS {}\n"
                       "#define LEVEL_SPAN {}\n"
                       "#define HALF_WIDENING_PX {:.6f}\n"
                       "#define EDGE_ON_MIN {:.6f}\n"
                       "#define EDGE_ON_FULL {:.6f}\n",
                   GRID_SPACING_FACTOR, std::log2(GRID_SPACING_FACTOR), GRID_MIN_SPACING_PX,
                   std::log2(GRID_FULL_SPACING_PX / GRID_MIN_SPACING_PX), GRID_LEVELS,
                   LEVEL_SPAN, (GRID_FULL_WIDTH_PX - 1.f) / 2.f, GRID_EDGE_ON_SINES.first,
                   GRID_EDGE_ON_SINES.second)
           + std::string(defines) + std::string(body);
}

// GLSL's smoothstep()
float smoothstep(float edge0, float edge1, float x) {
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
}  // namespace


// Under the eye at the height h the plane is seen at the sine 1, and at the distance r from
// there at h / sqrt(h^2 + r^2): the square reaches r = h / s for the sine s the grid has faded
// out at, which holds every point seen at more. In orthographic a window offset (u, v) px is
// the point of the plane eye + (u right + v down) / scale + t forward, whose z is 0.
std::optional<GridMath::Extent> GridMath::extent(const Projection& projection,
        sf::Vector2<double> window_size) {
    using Vec = Projection::Vec;
    const double edge_on = Constants::Graphics::GRID_EDGE_ON_SINES.first;
    const Vec eye = projection.eye_position();
    if (projection.kind == Projection::Kind::ORTHOGRAPHIC) {
        const double sine = std::abs(projection.forward.z);
        if (!(sine > edge_on) || !(window_size.x > 0.0 && window_size.y > 0.0)) {
            return std::nullopt;
        }
        // Under where the view's axis meets the window, as far as the farthest corner from there
        const Vec centre = eye - eye.z / projection.forward.z * projection.forward;
        const sf::Vector2<double> reach_px(
                std::max(projection.axis_px.x, window_size.x - projection.axis_px.x),
                std::max(projection.axis_px.y, window_size.y - projection.axis_px.y));
        return Extent{.centre = {centre.x, centre.y, 0.0},
                .radius_m = reach_px.length() / projection.scale / sine,
                .scale = projection.scale};
    }
    const double height_m = std::abs(eye.z);
    const double radius_m = height_m / edge_on;
    // Nothing of the square as far as the near plane: its corners are its farthest points
    if (!(height_m > 0.0)
            || std::sqrt(height_m * height_m + 2.0 * radius_m * radius_m) < projection.near_m) {
        return std::nullopt;
    }
    return Extent{.centre = {eye.x, eye.y, 0.0}, .radius_m = radius_m,
            .scale = projection.scale / height_m};
}

// The view's axis meets the plane h / s from the eye, s the sine of its angle to the plane
std::optional<double> GridMath::view_scale(const Projection& projection) {
    if (projection.kind == Projection::Kind::ORTHOGRAPHIC) {
        return projection.scale;
    }
    const double height = projection.eye_position().z;
    if (height == 0.0) {
        return std::nullopt;
    }
    const double sine = std::abs(projection.forward.z);
    const bool looks_at = height * projection.forward.z < 0.0
                          && sine > Constants::Graphics::GRID_EDGE_ON_SINES.first;
    return projection.scale / std::abs(height) * (looks_at ? sine : 1.0);
}

double GridMath::unit_m(double scale) {
    using namespace Constants::Graphics;
    return std::pow(GRID_SPACING_FACTOR, finest_level(scale) - GRID_FINER_LEVELS);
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
    const int level = std::clamp(finest_level(1.0 / units_per_px), 0, LEVEL_SPAN);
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

float GridMath::edge_on_fade(float sine) {
    using Constants::Graphics::GRID_EDGE_ON_SINES;
    return smoothstep(GRID_EDGE_ON_SINES.first, GRID_EDGE_ON_SINES.second, sine);
}


Grid::Grid() : square(sf::PrimitiveType::TriangleStrip, 4) {
    if (!shader.loadFromMemory(shader_source(grid_vertex_shader),
                shader_source(grid_fragment_shader))
            || !occluded_shader.loadFromMemory(shader_source(grid_vertex_shader),
                    shader_source(grid_fragment_shader, "#define DISCS\n"))) {
        throw std::runtime_error("Failed to load the grid's shaders");
    }
    square[0].position = {-1.f, -1.f};
    square[1].position = {1.f, -1.f};
    square[2].position = {-1.f, 1.f};
    square[3].position = {1.f, 1.f};
    for (sf::Shader* each : {&shader, &occluded_shader}) {
        each->setUniform("color", sf::Glsl::Vec4(Constants::Graphics::GRID_COLOR));
    }
}

void Grid::draw(sf::RenderTarget& target, const Projection& projection,
        const sf::Texture* disc_cover, const Cue::Depth& depth) {
    using namespace Constants::Graphics;
    using Vec = Projection::Vec;
    sf::Shader& shader = disc_cover ? occluded_shader : this->shader;
    const sf::Vector2f size(target.getSize());
    const std::optional<GridMath::Extent> extent =
            GridMath::extent(projection, sf::Vector2<double>(size));
    if (!extent) {
        return;
    }
    const Vec centre = extent->centre;
    const double radius_m = extent->radius_m;
    // The shader's unit, and its origin: the multiple of the coarsest spacing it may draw nearest
    // to the centre (std::remainder() is exact), so that its positions stay small
    const double unit_m = GridMath::unit_m(extent->scale);
    const double coarsest_m = unit_m * std::pow(GRID_SPACING_FACTOR, LEVEL_SPAN + GRID_LEVELS - 1);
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
    if (disc_cover) {
        shader.setUniform("nearest", *disc_cover);
        shader.setUniform("depth_scale",
                sf::Glsl::Vec2(static_cast<float>(radius_m * depth.inverse_target),
                        static_cast<float>(depth.front_m * depth.inverse_target)));
    }
    sf::RenderStates states(sf::BlendAlpha);
    states.shader = &shader;
    target.draw(square, states);
}
