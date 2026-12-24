#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include "Camera/Camera.hpp"
#include "Constants/Constants.hpp"
#include "Render/Grid.hpp"
#include "RendererGlTest.hpp"


namespace {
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


void Tests::grid(HdrRenderer& renderer, sf::RenderTexture& window) {
    RUN(test_grid);
    RUN(test_grid_behind_discs, renderer, window);
}
