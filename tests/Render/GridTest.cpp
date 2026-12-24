#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

#include "Camera/Camera.hpp"
#include "Constants/Constants.hpp"
#include "Render/Grid.hpp"
#include "RenderTest.hpp"


namespace {
// The reference grid's rules: the levels by their spacing on screen and their weights, the lines'
// coverage, which zooming changes without a jump, and the fades
void test_grid_math() {
    using namespace Constants::Graphics;
    // The finest level shown is more than GRID_MIN_SPACING_PX apart, and at most a level more, at
    // every scale the camera allows
    bool finest = true;
    for (double unit_px = 1e-60; unit_px < 1e20; unit_px *= 1.37) {
        const double spacing_px =
                std::pow(GRID_SPACING_FACTOR, GridMath::finest_level(unit_px)) * unit_px;
        finest &= spacing_px > GRID_MIN_SPACING_PX * (1.0 - 1e-9)
                  && spacing_px <= GRID_SPACING_FACTOR * GRID_MIN_SPACING_PX * (1.0 + 1e-9);
    }
    CHECK(finest);
    // The finest level at full weight, at least GRID_FULL_SPACING_PX apart and at most a level more
    bool full = true;
    for (double unit_px = 1e-60; unit_px < 1e20; unit_px *= 1.37) {
        const double spacing_px =
                std::pow(GRID_SPACING_FACTOR, GridMath::full_level(unit_px)) * unit_px;
        full &= spacing_px >= GRID_FULL_SPACING_PX * (1.0 - 1e-9)
                && spacing_px < GRID_SPACING_FACTOR * GRID_FULL_SPACING_PX * (1.0 + 1e-9)
                && GridMath::line_weight(static_cast<float>(spacing_px)) > 0.999f;
    }
    CHECK(full);
    CHECK(GridMath::full_level(GRID_FULL_SPACING_PX) == 0
            && GridMath::full_level(GRID_FULL_SPACING_PX * 1.01) == 0
            && GridMath::full_level(GRID_FULL_SPACING_PX / 1.01) == 1);
    CHECK(GridMath::finest_level(GRID_MIN_SPACING_PX * 2.0) == 0);
    CHECK(GridMath::finest_level(GRID_MIN_SPACING_PX / 2.0) == 1);
    CHECK(GridMath::finest_level(GRID_MIN_SPACING_PX * 5.0) == -1);
    // Weights: none up to the minimum spacing, full from the full spacing, half at their
    // geometric mean
    CHECK(GridMath::line_weight(GRID_MIN_SPACING_PX) == 0.f && GridMath::line_weight(1.f) == 0.f);
    CHECK(GridMath::line_weight(GRID_FULL_SPACING_PX) == 1.f && GridMath::line_weight(1e9f) == 1.f);
    CHECK_NEAR(GridMath::line_weight(std::sqrt(GRID_MIN_SPACING_PX * GRID_FULL_SPACING_PX)), 0.5,
            1e-6);

    // Lines a unit apart 24 px apart: a pixel centred on a line of the coarsest level shown is lit
    // fully, on the finest at its weight, half a pixel off at half that, and between lines not
    const float per_px = 1.f / 24.f;
    const float coarsest = static_cast<float>(GRID_SPACING_FACTOR * GRID_SPACING_FACTOR);
    CHECK(GridMath::lines(0.f, per_px) == 1.f && GridMath::lines(-3.f * coarsest, per_px) == 1.f);
    CHECK_NEAR(GridMath::lines(1.f, per_px), GridMath::line_weight(24.f), 1e-6);
    CHECK_NEAR(GridMath::lines(1.f + 0.5f * per_px, per_px), 0.5 * GridMath::line_weight(24.f),
            1e-5);
    CHECK(GridMath::lines(0.5f, per_px) == 0.f
            && GridMath::lines(1.f + 1.5f * per_px, per_px) == 0.f);
    // Widths: 1 px up to half the full weight, GRID_FULL_WIDTH_PX at it, so a pixel 1.1 px from a
    // line of the coarsest level is lit by its extra width, and one as far from the finest's isn't
    CHECK(GridMath::line_width(0.f) == 1.f && GridMath::line_width(0.5f) == 1.f
            && GridMath::line_width(1.f) == GRID_FULL_WIDTH_PX);
    CHECK_NEAR(GridMath::line_width(0.75f), (1.f + GRID_FULL_WIDTH_PX) / 2.f, 1e-6);
    CHECK_NEAR(GridMath::lines(1.1f * per_px, per_px), (GRID_FULL_WIDTH_PX + 1.f) / 2.f - 1.1f,
            1e-5);
    CHECK(GridMath::lines(1.f + 1.1f * per_px, per_px) == 0.f);
    // Where zooming out takes another level (lines a unit apart FACTOR / MIN_SPACING_PX px
    // apart), the coarsest level's lines become the next one's, as wide: a pixel 1 px from one
    // that isn't a line of the coarser level taken is lit alike on either side
    const auto change = static_cast<float>(GRID_SPACING_FACTOR / GRID_MIN_SPACING_PX);
    const float line = coarsest * static_cast<float>(GRID_SPACING_FACTOR);
    const float near_line = GridMath::lines(line + change, change * 0.9999f);
    CHECK_NEAR(near_line, (GRID_FULL_WIDTH_PX - 1.f) / 2.f, 1e-3);
    CHECK_NEAR(GridMath::lines(line + change, change * 1.0001f), near_line, 1e-3);
    // The levels end: far coarser than the coarsest, the lines fade out (a unit 1e-7 px wide),
    // and none are finer than the unit's (a unit 1e4 px wide: no lines 1/256 units, 39 px, apart)
    CHECK(GridMath::lines(0.f, 1e7f) == 0.f && GridMath::lines(1.f / 256.f, 1e-4f) == 0.f);
    // The coarsest level a pixel's finest may be: its lines take over where the one below fades out
    const int span = GRID_FINER_LEVELS + GRID_COARSER_LEVELS;
    const auto top = static_cast<float>(std::pow(GRID_SPACING_FACTOR, span));
    CHECK(GridMath::lines(top, top / 13.f) > 0.f && GridMath::lines(top / 4.f, top / 13.f) == 0.f);
    // Zooming changes every pixel's light continuously, across the levels' changes too
    bool continuous = true;
    for (const float p : {0.f, 0.37f, 1.f, 2.5f, 4.f, 7.9f, 16.f, 21.3f, 64.f, 100.f}) {
        float previous = GridMath::lines(p, 1e-4f);
        for (float units_per_px = 1e-4f; units_per_px < 1e4f; units_per_px *= 1.001f) {
            const float lit = GridMath::lines(p, units_per_px);
            continuous &= std::abs(lit - previous) < 0.01f;
            previous = lit;
        }
    }
    CHECK(continuous);

    // The edge-on fade
    CHECK(GridMath::edge_on_fade(0.f) == 0.f && GridMath::edge_on_fade(GRID_EDGE_ON_SINES.first)
            == 0.f);
    CHECK(GridMath::edge_on_fade(GRID_EDGE_ON_SINES.second) == 1.f
            && GridMath::edge_on_fade(1.f) == 1.f);
    CHECK_NEAR(GridMath::edge_on_fade((GRID_EDGE_ON_SINES.first + GRID_EDGE_ON_SINES.second) / 2.f),
            0.5, 1e-6);
    bool monotonic = true;
    for (float x = 0.f; x < 1.2f; x += 0.01f) {
        monotonic &= GridMath::edge_on_fade(x + 0.01f) >= GridMath::edge_on_fade(x);
    }
    CHECK(monotonic);
}

// Where the grid is drawn: in perspective around the point under the eye, whatever the camera's
// target, as far as the plane is seen at more than the angle it has faded out at, with the scale
// under the eye; in orthographic around the point under the view's axis, as far as the window;
// nowhere edge-on or nearer than the near plane. And the scale where the camera looks at the
// plane, which the config panel's spacing is at.
void test_grid_extent() {
    using namespace Constants::Graphics;
    using Kind = Projection::Kind;
    using Vec = Projection::Vec;
    constexpr double DEG = std::numbers::pi / 180.0;
    const sf::Vector2<double> window(1600.0, 900.0);
    const double focal = 450.0 / std::tan(22.5 * DEG);
    const double edge_on = GRID_EDGE_ON_SINES.first;
    const auto camera = [&](Kind kind, Vec target, double distance, double yaw_deg,
                                double pitch_deg) {
        return Camera({.kind = kind, .target = target, .distance_m = distance,
                              .yaw_rad = yaw_deg * DEG, .pitch_rad = pitch_deg * DEG,
                              .fov_rad = 45.0 * DEG},
                window);
    };
    // Perspective: under the eye, 1 / edge_on heights to each side, at the scale under the eye,
    // above the plane and below it, and the same wherever the target is along the view's axis
    for (const double pitch : {35.0, -35.0, 90.0, 4.0}) {
        Camera orbit = camera(Kind::PERSPECTIVE, {3e11, -1e11, 2e9}, 5e10, 40.0, pitch);
        const Vec eye = orbit.projection().eye_position();
        const std::optional<GridMath::Extent> extent =
                GridMath::extent(orbit.projection(), window);
        CHECK(extent.has_value());
        if (!extent) {
            continue;
        }
        const double height = std::abs(eye.z);
        CHECK(extent->centre == Vec(eye.x, eye.y, 0.0));
        CHECK_NEAR(extent->radius_m, height / edge_on, 1e-9 * height);
        CHECK_NEAR(extent->scale, focal / height, 1e-12 * focal / height);
        // The plane's farthest point seen at the sine it fades out at is on the square's rim
        const Vec rim(eye.x + extent->radius_m, eye.y, 0.0);
        CHECK_NEAR(height / (rim - eye).length(), edge_on / std::sqrt(1.0 + edge_on * edge_on),
                1e-9);
        for (const double factor : {1e-6, 1e3}) {
            Camera flown = orbit;
            CHECK(flown.scale_distance(factor));
            const std::optional<GridMath::Extent> same =
                    GridMath::extent(flown.projection(), window);
            CHECK(same.has_value());
            if (same) {
                // To the rounding of the eye's world coordinates
                CHECK_NEAR((same->centre - extent->centre).length(), 0.0,
                        1e-4 * std::max(factor, 1.0));
                CHECK_NEAR(same->radius_m, extent->radius_m, 1e-9 * extent->radius_m);
                CHECK_NEAR(same->scale, extent->scale, 1e-9 * extent->scale);
            }
        }
    }
    // The units: GRID_FINER_LEVELS levels finer than the finest level at the extent's scale
    for (const double scale : {1e-20, 0.375, 3.0, 7e15}) {
        CHECK_NEAR(GridMath::unit_m(scale) * std::pow(GRID_SPACING_FACTOR, GRID_FINER_LEVELS),
                std::pow(GRID_SPACING_FACTOR, GridMath::finest_level(scale)),
                1e-12 * GridMath::unit_m(scale));
    }
    // Nothing with the eye in the plane, or with all of the square nearer than the near plane (a
    // camera 1e-6 of its distance above the plane; 1e-2 of it shows)
    CHECK(!GridMath::extent(camera(Kind::PERSPECTIVE, {}, 1e9, 0.0, 0.0).projection(), window));
    CHECK(!GridMath::extent(
            camera(Kind::PERSPECTIVE, {0.0, 0.0, 1e3}, 1e9, 0.0, 0.0).projection(), window));
    CHECK(GridMath::extent(
            camera(Kind::PERSPECTIVE, {0.0, 0.0, 1e7}, 1e9, 0.0, 0.0).projection(), window)
                    .has_value());

    // Orthographic: under the view's axis, wherever the eye is along it, as far as the window's
    // corners reach on the plane, at the projection's scale; nothing edge-on
    for (const double z : {0.0, 4e10, -7e12}) {
        const Vec target(3e11, -1e11, z);
        const Projection projection =
                camera(Kind::ORTHOGRAPHIC, target, 5e10, -90.0, 30.0).projection();
        const std::optional<GridMath::Extent> extent = GridMath::extent(projection, window);
        CHECK(extent.has_value());
        if (!extent) {
            continue;
        }
        // The axis looks along (0, cos 30, -sin 30): it meets the plane z / tan 30 beyond the
        // target
        CHECK_NEAR((extent->centre - Vec(3e11, -1e11 + z / std::tan(30.0 * DEG), 0.0)).length(),
                0.0, 1e-14 * (3e11 + std::abs(z)));
        CHECK(extent->scale == projection.scale);
        CHECK_NEAR(extent->radius_m, window.length() / 2.0 / projection.scale / 0.5,
                1e-9 * extent->radius_m);
        // Every corner of the window is a point of the plane inside the square
        for (const sf::Vector2<double> corner : {sf::Vector2<double>(0.0, 0.0), window}) {
            const sf::Vector2<double> offset = (corner - projection.axis_px) / projection.scale;
            const Vec on_axis = projection.eye_position() + offset.x * projection.right
                                + offset.y * projection.down;
            const Vec on_plane = on_axis - on_axis.z / projection.forward.z * projection.forward;
            CHECK(std::abs(on_plane.x - extent->centre.x) <= extent->radius_m
                    && std::abs(on_plane.y - extent->centre.y) <= extent->radius_m);
        }
    }
    CHECK(!GridMath::extent(camera(Kind::ORTHOGRAPHIC, {}, 1e9, 0.0, 2.0).projection(), window));
    CHECK(!GridMath::extent(camera(Kind::ORTHOGRAPHIC, {}, 1e9, 0.0, 30.0).projection(), {}));

    // Where the camera looks at the plane: at its target in the plane, the target's scale; with
    // the axis past the plane's horizon, away from it or nearly along it, the scale under the eye
    const Camera at_target = camera(Kind::PERSPECTIVE, {3e11, -1e11, 0.0}, 5e10, 40.0, 35.0);
    CHECK_NEAR(*GridMath::view_scale(at_target.projection()), at_target.target_scale(),
            1e-12 * at_target.target_scale());
    const double height = 5e10 * std::sin(35.0 * DEG);
    Camera away = at_target;
    away.look({0.0, -400.0});  // up, past the horizon
    CHECK(away.projection().forward.z > 0.0);
    CHECK_NEAR(*GridMath::view_scale(away.projection()), focal / height, 1e-9 * focal / height);
    const Camera grazing = camera(Kind::PERSPECTIVE, {0.0, 0.0, 0.0}, 5e10, 40.0, 2.0);
    CHECK_NEAR(*GridMath::view_scale(grazing.projection()),
            focal / (5e10 * std::sin(2.0 * DEG)), 1e-9 * focal / 5e10);
    CHECK(!GridMath::view_scale(camera(Kind::PERSPECTIVE, {}, 5e10, 40.0, 0.0).projection()));
    const Camera flat = camera(Kind::ORTHOGRAPHIC, {1.0, 2.0, 3.0}, 5e10, 40.0, 35.0);
    CHECK(*GridMath::view_scale(flat.projection()) == flat.projection().scale);
}
}  // namespace


void Tests::grid() {
    RUN(test_grid_math);
    RUN(test_grid_extent);
}
