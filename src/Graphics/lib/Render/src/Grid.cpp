#include "Render/Grid.hpp"

#include <algorithm>
#include <cmath>

#include "Constants/Constants.hpp"
#include "Render/Shader.hpp"


namespace {
// A pixel's finest level is one of the levels 0 to this
constexpr int LEVEL_SPAN =
        Constants::Graphics::GRID_FINER_LEVELS + Constants::Graphics::GRID_COARSER_LEVELS;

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


Grid::Grid()
        : shader(load_shader({"grid.vert", "grid.frag"})),
          occluded_shader(load_shader({"grid.vert", "grid.frag"}, {"DISCS"})),
          square(sf::PrimitiveType::TriangleStrip, 4) {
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
