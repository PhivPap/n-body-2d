#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include "Camera/Camera.hpp"
#include "Check.hpp"
#include "Constants/Constants.hpp"
#include "Logger/Logger.hpp"
#include "NamedBodies/NamedBodies.hpp"
#include "Render/BodyRadius.hpp"
#include "Render/BodyVertex.hpp"
#include "Render/Colors.hpp"
#include "Render/Cue.hpp"
#include "Render/Disc.hpp"
#include "Render/Grid.hpp"
#include "Render/HdrRenderer.hpp"
#include "Render/Lighting.hpp"
#include "Render/RenderGroups.hpp"
#include "Render/Shadow.hpp"
#include "Render/ToneMath.hpp"
#include "Render/WorldTrails.hpp"

using Vector = sf::Vector3<double>;
using ColorMode = Config::Graphics::ColorMode;
using Style = Config::Graphics::GroupStyle;


namespace {
// Bodies with these ids, of unit mass at the origin, at rest
Bodies make_bodies(std::vector<std::string> ids) {
    const size_t n = ids.size();
    return Bodies(std::move(ids), std::vector<double>(n, 1.0), std::vector<Vector>(n),
            std::vector<Vector>(n));
}

// `count` ids `prefix` + number appended
void add_numbered(std::vector<std::string>& ids, const std::string& prefix, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        ids.push_back(prefix + std::to_string(i));
    }
}

RenderGroups make_groups(const Bodies& bodies, const RenderGroups::Styles& styles = {}) {
    using namespace Constants::Graphics;
    return RenderGroups(bodies, group_ids(bodies, NAMED_GROUP_MAX_SIZE, NAMED_SEQUENCE_MAX_SIZE),
            styles);
}

Style style(sf::Color color, float brightness = 1.f) {
    return {.color_str = "", .color = color, .brightness = brightness};
}

void test_srgb() {
    bool round_trips = true;  // every 8-bit value
    for (int c = 0; c < 256; c++) {
        round_trips &= std::lround(255.f * Colors::to_srgb(Colors::to_linear(c / 255.f))) == c;
    }
    CHECK(round_trips);
    CHECK(Colors::to_linear(0.f) == 0.f && Colors::to_srgb(0.f) == 0.f);
    CHECK_NEAR(Colors::to_linear(1.f), 1.0, 1e-6);
    CHECK_NEAR(Colors::to_srgb(1.f), 1.0, 1e-6);
    CHECK_NEAR(Colors::to_linear(0.5f), 0.214041, 1e-6);
    CHECK(Colors::to_srgb(-1.f) == 0.f && Colors::to_srgb(2.f) == Colors::to_srgb(1.f));
    const sf::Color color(12, 200, 255);
    CHECK(Colors::to_srgb(Colors::to_linear(color)) == color);
}

void test_unit_luminance() {
    const sf::Vector3f color(0.2f, 0.5f, 0.1f);
    const sf::Vector3f unit = Colors::unit_luminance(color);
    CHECK_NEAR(Colors::luminance(unit), 1.0, 1e-6);
    CHECK_NEAR(unit.x / unit.y, color.x / color.y, 1e-6);
    CHECK_NEAR(unit.z / unit.y, color.z / color.y, 1e-6);
    CHECK(Colors::unit_luminance({}) == sf::Vector3f());
    CHECK_NEAR(Colors::luminance(Colors::to_linear(sf::Color::White)), 1.0, 1e-6);
}

void test_display_hue() {
    const sf::Vector3f green = Colors::to_linear(sf::Color(0x19, 0x9e, 0x70));
    CHECK(Colors::display_hue(green) == sf::Color(0x2f, 0xff, 0xb7));  // brightened
    CHECK(Colors::display_hue(0.3f * green) == Colors::display_hue(green));
    const sf::Color blue(0x7f, 0xb2, 0xff);  // already at full brightness
    CHECK(Colors::display_hue(Colors::to_linear(blue)) == blue);
    CHECK(Colors::display_hue({}) == sf::Color::Black);
}

void test_ramps() {
    using Constants::Graphics::DENSITY_STOPS, Constants::Graphics::SPEED_STOPS;
    const auto speed = [](float t) { return Colors::to_srgb(Colors::ramp_linear(SPEED_STOPS, t)); };
    CHECK(speed(0.f) == SPEED_STOPS[0] && speed(1.f) == SPEED_STOPS[3]);
    CHECK(speed(1.f / 3.f) == SPEED_STOPS[1] && speed(2.f / 3.f) == SPEED_STOPS[2]);
    CHECK(Colors::ramp_display(DENSITY_STOPS, 0.f) == DENSITY_STOPS[0]);
    CHECK(Colors::ramp_display(DENSITY_STOPS, 0.5f) == DENSITY_STOPS[8]);
    CHECK(Colors::ramp_display(DENSITY_STOPS, 1.f) == DENSITY_STOPS[16]);
    // Midway, in linear RGB or in sRGB values
    const std::array<sf::Color, 2> black_white = {sf::Color::Black, sf::Color::White};
    CHECK(Colors::ramp_linear(black_white, 0.5f) == sf::Vector3f(0.5f, 0.5f, 0.5f));
    CHECK(Colors::ramp_display(black_white, 0.5f) == sf::Color(128, 128, 128));
    CHECK(speed(-1.f) == speed(0.f) && speed(2.f) == speed(1.f));  // clamped
    CHECK(Colors::ramp_display(DENSITY_STOPS, 5.f) == DENSITY_STOPS[16]);
}

void test_body_vertex() {
    sf::Vertex vertex;
    CHECK(BodyVertex::group(vertex) == 255);  // why every body's group is written at startup
    BodyVertex::set_depth(vertex, 0x1234);
    BodyVertex::set_size(vertex, 99);
    BodyVertex::set_group(vertex, 7);
    const sf::Color neutral(7, Cue::SIZE_NEUTRAL << 1, Cue::DEPTH_NEUTRAL >> 8,
            Cue::DEPTH_NEUTRAL & 0xff);
    CHECK(vertex.color == neutral && !BodyVertex::highlighted(vertex)
            && BodyVertex::depth(vertex) == Cue::DEPTH_NEUTRAL
            && BodyVertex::size(vertex) == Cue::SIZE_NEUTRAL);
    BodyVertex::set_highlight(vertex, true);
    CHECK(BodyVertex::highlighted(vertex) && BodyVertex::group(vertex) == 7
            && BodyVertex::size(vertex) == Cue::SIZE_NEUTRAL);
    BodyVertex::set_highlight(vertex, true);
    CHECK(BodyVertex::highlighted(vertex));
    BodyVertex::set_highlight(vertex, false);
    CHECK(!BodyVertex::highlighted(vertex) && vertex.color == neutral);
    // The cues' codes, each leaving the rest
    BodyVertex::set_highlight(vertex, true);
    for (const uint16_t code : {0, 1, 255, 256, 0x8000, 0xabcd, 0xffff}) {
        BodyVertex::set_depth(vertex, code);
        CHECK(BodyVertex::depth(vertex) == code && BodyVertex::group(vertex) == 7
                && BodyVertex::highlighted(vertex) && BodyVertex::size(vertex) == Cue::SIZE_NEUTRAL);
    }
    for (const uint8_t code : {0, 1, 64, 126, 127}) {
        BodyVertex::set_size(vertex, code);
        CHECK(BodyVertex::size(vertex) == code && BodyVertex::highlighted(vertex)
                && BodyVertex::depth(vertex) == 0xffff && BodyVertex::group(vertex) == 7);
    }
    BodyVertex::set_highlight(vertex, false);
    CHECK(BodyVertex::size(vertex) == 127 && !BodyVertex::highlighted(vertex));
    // A body with a radius: the depth code's top bit, which no positive float's code has
    CHECK(BodyVertex::sized(vertex)
            && Cue::depth_code(std::numeric_limits<float>::max()) < BodyVertex::SIZED);
    BodyVertex::set_depth(vertex, Cue::DEPTH_NEUTRAL);
    CHECK(!BodyVertex::sized(vertex));
    BodyVertex::set_depth(vertex, Cue::DEPTH_NEUTRAL | BodyVertex::SIZED);
    CHECK(BodyVertex::sized(vertex) && BodyVertex::size(vertex) == 127);
}

// The cues' law and their codes: the codes' precision and clamps, the depth codes of both
// projections, the depth cue's floor, the size factor, and the shaders' factor, growth and light
// spread over a grown splat
void test_cue() {
    using namespace Constants::Graphics;
    // Depth codes: the squared distance ratio to 2^-8 (its log2 to 0.003 / 2), exact at powers of
    // 2, the neutral one at the target's distance, an infinity's far away
    std::mt19937 random(11);
    std::uniform_real_distribution<float> log2_ratio_sq(-14.f, 60.f);
    float code_error = 0.f;
    for (int k = 0; k < 10000; k++) {
        const float x = log2_ratio_sq(random);
        code_error = std::max(code_error,
                std::abs(Cue::depth_log2(Cue::depth_code(std::exp2(x))) + 0.5f * x));
    }
    CHECK(code_error <= 0.5f * std::log2(1.f + 1.f / 256.f) + 1e-5f && code_error > 1e-3f);
    bool powers = true;
    for (int e = -14; e <= 60; e++) {
        powers &= Cue::depth_log2(Cue::depth_code(std::ldexp(1.f, e))) == -0.5f * e;
    }
    CHECK(powers);
    CHECK(Cue::depth_code(1.f) == Cue::DEPTH_NEUTRAL && Cue::depth_log2(Cue::DEPTH_NEUTRAL) == 0.f);
    CHECK(Cue::depth_log2(Cue::depth_code(std::numeric_limits<float>::infinity())) <= -64.f);
    // Size codes: to half a step, clamped to 7 bits
    CHECK(Cue::size_code(0.f) == Cue::SIZE_NEUTRAL && Cue::size_log2(Cue::SIZE_NEUTRAL) == 0.f);
    CHECK(Cue::size_log2(Cue::size_code(13.3f)) == 13.5f
            && Cue::size_log2(Cue::size_code(-7.6f)) == -7.5f);
    CHECK(Cue::size_code(100.f) == Cue::SIZE_CODE_MAX && Cue::size_code(-100.f) == 1);
    // A dark body's: no light at all
    constexpr float INF = std::numeric_limits<float>::infinity();
    CHECK(Cue::size_code(-INF) == Cue::SIZE_DARK && Cue::size_log2(Cue::SIZE_DARK) == -INF
            && std::exp2(Cue::log2_factor(Cue::DEPTH_NEUTRAL, Cue::SIZE_DARK, 2.f)) == 0.f);
    CHECK(Cue::size_log2(2e6, 1e6) == 2.f && Cue::size_log2(1e6, 1e6) == 0.f);
    // Depth codes in perspective: the squared distance ratio, whatever the distance (a distance
    // that isn't a number far away); at least a body's radius away
    const Cue::Depth depth = Cue::depth(10.0, true);
    CHECK(depth.active && !Cue::depth(10.0, false).active && !depth.orthographic);
    CHECK(depth.ratio_sq(100.0) == 1.f && depth.ratio_sq(400.0) == 4.f
            && depth.ratio_sq(25.0) == 0.25f && depth.ratio_sq(0.0) == 0.f
            && depth.ratio_sq(1e-6) == 1e-8f);
    CHECK(Cue::depth_log2(Cue::depth_code(depth.ratio_sq(std::numeric_limits<double>::quiet_NaN())))
            < -60.f);
    CHECK(depth.ratio_sq(1e300) == std::numeric_limits<float>::infinity());
    CHECK(depth.code({0.0, 0.0, 1.0}, 2.0) == Cue::depth_code(depth.ratio_sq(4.0))
            && depth.code({0.0, 3.0, 0.0}, 2.0) == Cue::depth_code(depth.ratio_sq(9.0))
            && depth.code({3.0, 0.0, 4.0}) == Cue::depth_code(depth.ratio_sq(25.0)));
    // In orthographic: the depth behind the front plane, 0 in front of it, whatever the distance
    // from the view's axis
    const Cue::Depth ortho = Cue::orthographic_depth(10.0, -5.0);
    CHECK(ortho.active && ortho.orthographic);
    CHECK(ortho.behind_sq(15.0) == 4.f && ortho.behind_sq(-5.0) == 0.f
            && ortho.behind_sq(-50.0) == 0.f && ortho.behind_sq(0.0) == 0.25f);
    CHECK(ortho.code({1e6, -1e6, 15.0}, 1e9) == Cue::depth_code(4.f)
            && ortho.code({0.0, 0.0, -7.0}) == Cue::depth_code(0.f));
    // The factor: k times the depth's log2 plus the size's, the depth cue's at most at
    // CUE_MIN_DISTANCE_FRACTION of d_t
    CHECK(Cue::log2_factor(Cue::depth_code(8.f), Cue::size_code(3.f), 2.f) == 0.f);
    CHECK(Cue::log2_factor(Cue::DEPTH_NEUTRAL, Cue::SIZE_NEUTRAL, 3.f) == 0.f
            && Cue::log2_factor(Cue::depth_code(0.25f), Cue::size_code(-2.f), 0.f) == -2.f);
    const float floor_log2 = -static_cast<float>(std::log2(CUE_MIN_DISTANCE_FRACTION));
    CHECK(Cue::depth_log2_max() == floor_log2
            && Cue::depth_cue_log2(Cue::depth_code(1e-9f), 2.f) == 2.f * floor_log2
            && Cue::depth_cue_log2(Cue::depth_code(0.f), 0.5f) == 0.5f * floor_log2
            && Cue::depth_cue_log2(Cue::depth_code(1.f / 64.f), 1.f) == 3.f
            && Cue::depth_cue_log2(Cue::depth_code(1e-9f), 0.f) == 0.f);
    // The floor is the near plane's distance: a body in view is at its own distance's light,
    // whatever the camera's distance (a hundredth of it away: 2^13.3 times a body's at d_t)
    CHECK(CUE_MIN_DISTANCE_FRACTION == CAMERA_NEAR_FRACTION);
    CHECK_NEAR(Cue::depth_cue_log2(Cue::depth_code(1e-4f), 2.f), std::log2(1e4), 0.01);

    // The distance the light is relative to: the camera's, within LIGHT_DISTANCE_FACTOR_MAX of
    // the starting one either way, so that the gain stays a float over the camera's whole range
    CHECK(Cue::light_distance(3e11, 1.6e12) == 3e11 && Cue::light_distance(1.6e12, 1.6e12) == 1.6e12
            && Cue::light_distance(1.6e12 * LIGHT_DISTANCE_FACTOR_MAX, 1.6e12)
                       == 1.6e12 * LIGHT_DISTANCE_FACTOR_MAX);
    CHECK(Cue::light_distance(CAMERA_DISTANCE_RANGE.first, 1.6e12)
            == 1.6e12 / LIGHT_DISTANCE_FACTOR_MAX);
    CHECK(Cue::light_distance(CAMERA_DISTANCE_RANGE.second, 1.6e12)
            == 1.6e12 * LIGHT_DISTANCE_FACTOR_MAX);
    for (const double start_m : {CAMERA_DISTANCE_RANGE.first, 1.6e12, CAMERA_DISTANCE_RANGE.second}) {
        for (const double distance_m : {CAMERA_DISTANCE_RANGE.first, CAMERA_DISTANCE_RANGE.second}) {
            const double ratio = start_m / Cue::light_distance(distance_m, start_m);
            const auto gain = static_cast<float>(ratio * ratio);
            CHECK(std::isnormal(gain) && std::isnormal(TONE_SOFTENING / gain / 256.f));
        }
    }
}

// A view from the origin down +z, x right and y down, its axis at (400, 300) of an 800 x 600
// window: perspective at a focal length of 100 px, orthographic at 10 px/m
Projection eye_view(Projection::Kind kind) {
    using Kind = Projection::Kind;
    return {.kind = kind, .eye = {}, .right = {1.0, 0.0, 0.0}, .down = {0.0, 1.0, 0.0},
            .forward = {0.0, 0.0, 1.0}, .scale = kind == Kind::PERSPECTIVE ? 100.0 : 10.0,
            .axis_px = {400.0, 300.0}, .near_m = 0.01, .reference_scale = 10.0};
}

// What decides which bodies are discs through it: splats `diameter` px wide
Disc::View disc_look(const Projection& projection, double diameter = 1.0) {
    return {.projection = projection, .body_diameter_px = diameter};
}

// Bodies at their real size: a disc's radius and area on screen; when a body turns into one (past
// its splat's radius), and nothing with the eye inside it; its
// silhouette's bounds against its outline's points, unbounded across the eye's plane, none behind
// the eye or out of the window; where lines of sight meet it and what it hides, in both
// projections; and what the renderer gets
void test_discs() {
    using Kind = Projection::Kind;
    using Look = Disc::Look;
    using Vec = Projection::Vec;
    constexpr double PI = std::numbers::pi;
    constexpr double NaN = std::numeric_limits<double>::quiet_NaN();
    const Projection persp = eye_view(Kind::PERSPECTIVE), ortho = eye_view(Kind::ORTHOGRAPHIC);
    const sf::Vector2<double> window(800.0, 600.0);
    const double r_px = 100.0 / std::sqrt(99.0);  // a sphere of 1 m, 10 m away
    // Its radius on screen: f tan(alpha) in perspective, the same off the axis at the same
    // distance; R scale in orthographic, at any depth; infinite with the eye inside
    CHECK_NEAR(Disc::radius_px(persp, {0.0, 0.0, 10.0}, 1.0), r_px, 1e-12);
    CHECK_NEAR(Disc::radius_px(persp, {6.0, 0.0, 8.0}, 1.0), r_px, 1e-12);
    CHECK(Disc::radius_px(ortho, {3.0, 4.0, -50.0}, 2.0) == 20.0);
    CHECK(std::isinf(Disc::radius_px(persp, {0.0, 0.5, 0.5}, 1.0)));
    // Its splat's: half the diameter, in both projections
    CHECK(Disc::splat_radius_px(disc_look(persp, 5.0)) == 2.5
            && Disc::splat_radius_px(disc_look(ortho)) == 0.5);
    // Its trail's: the body's between its splat's and TRAIL_WIDTH_MAX_PX, or the splat's where that
    // is wider; the splat's where it isn't a number
    constexpr double WIDEST = Constants::Graphics::TRAIL_WIDTH_MAX_PX / 2.0;
    CHECK(Disc::trail_radius_px(disc_look(persp), 0.0) == 0.5
            && Disc::trail_radius_px(disc_look(persp), 0.75 * WIDEST) == 0.75 * WIDEST
            && Disc::trail_radius_px(disc_look(persp), 400.0) == WIDEST
            && Disc::trail_radius_px(disc_look(persp), INFINITY) == WIDEST
            && Disc::trail_radius_px(disc_look(persp, 40.0), 0.0) == 20.0
            && Disc::trail_radius_px(disc_look(persp, 40.0), 400.0) == 20.0
            && Disc::trail_radius_px(disc_look(persp), NaN) == 0.5);
    // A point up to its splat's radius (0.5 px: a sphere of 0.05 m 10 m away), then a disc;
    // nothing with the eye inside; a point where it isn't a number
    const Disc::View plain = disc_look(persp);
    CHECK(Disc::look(plain, {0.0, 0.0, 10.0}, 0.0499) == Look::POINT
            && Disc::look(plain, {0.0, 0.0, 10.0}, 0.0501) == Look::DISC
            && Disc::look(disc_look(persp, 3.0), {0.0, 0.0, 10.0}, 0.149) == Look::POINT
            && Disc::look(disc_look(persp, 3.0), {0.0, 0.0, 10.0}, 0.151) == Look::DISC);
    CHECK(Disc::look(plain, {0.3, 0.0, 0.0}, 0.5) == Look::INSIDE
            && Disc::look(disc_look(ortho), {0.3, 0.0, 0.0}, 0.5) == Look::DISC
            && Disc::look(plain, {NaN, 0.0, 1.0}, 0.5) == Look::POINT);
    // Its area: its solid angle times f^2, pi / 12 more, which a small one on the axis has on
    // screen with its anti-aliased edge, pi (r^2 + 1/12); with the eye inside, a hemisphere's
    const double r_small = 100.0 * 0.2 / std::sqrt(100.0 - 0.04);
    CHECK(std::abs(Disc::area_px(persp, {0.0, 0.0, 10.0}, 0.2)
                          / (PI * (r_small * r_small + 1.0 / 12.0))
                  - 1.0)
            < 1e-3);
    CHECK_NEAR(Disc::area_px(persp, {0.0, 0.0, 2.0}, 1.0),
            2.0 * PI * (1.0 - std::cos(PI / 6.0)) * 1e4 + PI / 12.0, 1e-8);
    CHECK_NEAR(Disc::area_px(persp, {0.0, 0.5, 0.0}, 1.0), 2.0 * PI * 1e4 + PI / 12.0, 1e-8);
    CHECK_NEAR(Disc::area_px(ortho, {0.0, 0.0, 5.0}, 2.0), PI * (400.0 + 1.0 / 12.0), 1e-9);
    // Its light a pixel over its splat's: spread over that area, all that the splat gives, which
    // is what its anti-aliased disc's coverages add up to, or a tent's 1. As much a pixel as the
    // splat where it turns into it (a tent's 5% apart), whatever the splats' size, and
    // (r_splat / r)^2 of it far above.
    for (const double diameter_px : {1.0, 2.0, 5.0, 50.0}) {
        const Disc::View view = disc_look(ortho, diameter_px);
        double sum = 0.0;  // over the pixels around a splat, at 16 places on them
        for (int k = 0; k < 16; k++) {
            for (int y = -27; y <= 27; y++) {
                for (int x = -27; x <= 27; x++) {
                    const double d = std::hypot(x + 0.25 * (k % 4), y + 0.25 * (k / 4));
                    sum += std::clamp(0.5 * diameter_px + 0.5 - d, 0.0, 1.0) / 16.0;
                }
            }
        }
        CHECK_NEAR(Disc::splat_area_px(view) / (diameter_px == 1.0 ? 1.0 : sum), 1.0, 0.01);
        const double at_splat_m = 0.05 * diameter_px;  // 10 px/m
        CHECK_NEAR(Disc::light_per_px(view, {0.0, 0.0, 5.0}, at_splat_m), 1.0,
                diameter_px == 1.0 ? 0.05 : 1e-12);
        CHECK_NEAR(Disc::light_per_px(view, {0.0, 0.0, 5.0}, 1e4 * at_splat_m)
                           * Disc::area_px(ortho, {0.0, 0.0, 5.0}, 1e4 * at_splat_m),
                Disc::splat_area_px(view), 1e-9);
    }

    // Its bounds: on the axis the circle's; off it those of the outline (where the lines from the
    // eye touch the sphere), sampled
    const std::optional<Disc::Disc> centred = Disc::make(plain, 7, {0.0, 0.0, 10.0}, 1.0, window);
    CHECK(centred && centred->index == 7 && std::abs(centred->radius_px - r_px) < 1e-12
            && std::abs(centred->lo.x - (400.0 - r_px)) < 1e-9
            && std::abs(centred->hi.y - (300.0 + r_px)) < 1e-9
            && centred->light_per_px == 1.0 / Disc::area_px(persp, {0.0, 0.0, 10.0}, 1.0));
    const std::optional<Disc::Disc> among_big = Disc::make(disc_look(persp, 5.0), 7,
            {0.0, 0.0, 10.0}, 1.0, window);
    CHECK_NEAR(among_big->light_per_px / centred->light_per_px,
            Disc::splat_area_px(disc_look(persp, 5.0)), 1e-12);
    const Vec c(4.0, -2.5, 6.0);
    const double radius = 1.5;
    const std::optional<Disc::Disc> off = Disc::make(plain, 0, c, radius, window);
    const double d = std::sqrt(c.dot(c));
    const Vec u = c / d;
    const Vec e1 = Vec(-u.z, 0.0, u.x) / std::hypot(u.x, u.z);
    const Vec e2 = u.cross(e1);
    sf::Vector2<double> lo(1e9, 1e9), hi(-1e9, -1e9);
    for (int k = 0; k < 20000; k++) {
        const double phi = 2.0 * PI * k / 20000.0;
        const double tangent = std::sqrt(d * d - radius * radius);
        const Vec v = std::cos(phi) * e1 + std::sin(phi) * e2;
        const Vec p = tangent * ((tangent / d) * u + (radius / d) * v);
        const Vec w = persp.camera_to_window(p);
        lo = {std::min(lo.x, w.x), std::min(lo.y, w.y)};
        hi = {std::max(hi.x, w.x), std::max(hi.y, w.y)};
    }
    CHECK(off && std::abs(off->lo.x - lo.x) < 1e-3 && std::abs(off->lo.y - lo.y) < 1e-3
            && std::abs(off->hi.x - hi.x) < 1e-3 && std::abs(off->hi.y - hi.y) < 1e-3
            && off->lo.x <= lo.x && off->hi.y >= hi.y);
    // Unbounded where the sphere reaches the eye's plane; none behind the eye, or out of the
    // window (but for the pixel of its anti-aliased edge); none for a point
    const std::optional<Disc::Disc> across = Disc::make(plain, 0, {3.0, 0.0, 0.5}, 1.0, window);
    CHECK(across && std::isinf(across->lo.x) && std::isinf(across->hi.x) && across->lo.x < 0.0
            && std::isinf(across->lo.y) && std::isinf(across->hi.y));
    CHECK(!Disc::make(plain, 0, {0.0, 0.0, -5.0}, 1.0, window)
            && !Disc::make(plain, 0, {45.0, 0.0, 10.0}, 1.0, window)   // from 808 px
            && Disc::make(plain, 0, {44.0, 0.0, 10.0}, 1.0, window)    // from 799 px
            && !Disc::make(plain, 0, {0.0, 0.0, 10.0}, 0.01, window));
    const std::optional<Disc::Disc> flat = Disc::make(disc_look(ortho), 3, {3.0, -2.0, 50.0}, 1.0,
            window);
    CHECK(flat && flat->lo == sf::Vector2<double>(420.0, 270.0)
            && flat->hi == sf::Vector2<double>(440.0, 290.0));

    // Lines of sight: where they first meet the sphere, on it and before its middle; past its edge
    // none. Orthographic: its depth there.
    std::mt19937 random(3);
    std::uniform_real_distribution<double> across_bounds(0.0, 1.0);
    bool on = true;
    int hits = 0, misses = 0;
    for (int k = 0; k < 2000; k++) {
        const sf::Vector2<double> p(
                off->lo.x - 5.0 + (off->hi.x - off->lo.x + 10.0) * across_bounds(random),
                off->lo.y - 5.0 + (off->hi.y - off->lo.y + 10.0) * across_bounds(random));
        Vec ray((p.x - 400.0) / 100.0, (p.y - 300.0) / 100.0, 1.0);
        ray /= std::sqrt(ray.dot(ray));
        const Vec gap = c - ray.dot(c) * ray;  // from the line to the centre
        const std::optional<double> t = Disc::hit(*off, persp, p);
        if (t) {
            const Vec at = *t * ray - c;
            on &= std::abs(std::sqrt(at.dot(at)) - radius) < 1e-12 && *t < ray.dot(c);
            hits++;
        }
        else {
            on &= gap.dot(gap) > radius * radius;
            misses++;
        }
    }
    CHECK(on && hits > 500 && misses > 300);
    CHECK_NEAR(*Disc::hit(*flat, ortho, {433.0, 284.0}), 50.0 - std::sqrt(1.0 - 0.25), 1e-12);
    CHECK(!Disc::hit(*flat, ortho, {441.0, 280.0}));
    // What a disc hides: a point behind it, or inside; not in front of it, beside it, or behind the
    // eye. What lines of sight measure: distances from the eye, depths in orthographic.
    CHECK(Disc::hides(*off, persp, 2.0 * c) && Disc::hides(*off, persp, c)
            && !Disc::hides(*off, persp, 0.5 * c)
            && !Disc::hides(*off, persp, c + Vec(3.0, 0.0, 0.0))
            && !Disc::hides(*off, persp, -2.0 * c));
    CHECK(Disc::hides(*flat, ortho, {3.0, -2.0, 60.0})
            && Disc::hides(*flat, ortho, {3.5, -2.0, 50.0})
            && !Disc::hides(*flat, ortho, {3.0, -2.0, 49.0})
            && !Disc::hides(*flat, ortho, {5.0, -2.0, 60.0})
            && Disc::hides(*flat, ortho, {3.0, -2.0, 1e9}));
    CHECK(Disc::distance(persp, {3.0, 0.0, 4.0}) == 5.0
            && Disc::distance(ortho, {3.0, 0.0, 4.0}) == 4.0);

    // What the renderer gets: two triangles of the body's vertex over the bounds, a pixel wider and
    // clipped to the window a pixel wider, the body's index, and the shaders' data (the
    // orthographic one lit)
    sf::Vertex body;
    body.color = sf::Color(1, 2, 3, 4);
    body.texCoords = {5.f, 6.f};
    Disc::Batch batch;
    Disc::append(batch, *centred, body, persp, Cue::depth(10.0, true), window);
    Disc::append(batch, *across, body, persp, Cue::depth(10.0, true), window);
    Disc::append(batch, *flat, body, ortho, Cue::orthographic_depth(10.0, 45.0), window, true);
    CHECK(batch.size() == 3 && batch.indices == std::vector<uint32_t>({7, 0, 3})
            && batch.quads.getVertexCount() == 18);
    bool quads = true;
    for (size_t k = 0; k < batch.quads.getVertexCount(); k++) {
        quads &= batch.quads[k].color == body.color && batch.quads[k].texCoords == body.texCoords;
    }
    const auto lo_px = static_cast<float>(400.0 - r_px - 1.0);
    const auto hi_px = static_cast<float>(400.0 + r_px + 1.0);
    CHECK(quads
            && batch.quads[0].position
                       == sf::Vector2f(lo_px, static_cast<float>(300.0 - r_px - 1.0))
            && batch.quads[4].position.x == hi_px
            && batch.quads[6].position == sf::Vector2f(-1.f, -1.f)
            && batch.quads[10].position == sf::Vector2f(801.f, 601.f)
            && batch.quads[12].position == sf::Vector2f(419.f, 269.f));
    const auto vec4 = [](double x, double y, double z, double w) {
        return sf::Glsl::Vec4(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z),
                static_cast<float>(w));
    };
    const auto same = [](sf::Glsl::Vec4 a, sf::Glsl::Vec4 b) {
        return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
    };
    CHECK(batch.data.size() == 3 * Disc::DATA_TEXELS
            && same(batch.data[0], vec4(0.0, 0.0, 1.0, std::asin(0.1)))
            && same(batch.data[1], vec4(1.0, 0.1, centred->light_per_px, 0.0))
            && same(batch.data[2], vec4(400.0, 300.0, 100.0, 0.0))
            && same(batch.data[3], vec4(0.0, 0.0, 1.0, 0.0))
            && same(batch.data[8], vec4(430.0, 280.0, 10.0, 0.0))
            && same(batch.data[9], vec4(0.5, 0.1, flat->light_per_px, 0.0))
            && same(batch.data[10], vec4(400.0, 300.0, 10.0, 1.0))
            && same(batch.data[11], vec4(0.3, -0.2, 5.0, 1.0)));
    batch.points.append(body);
    batch.clear();
    CHECK(batch.size() == 0 && batch.indices.empty() && batch.quads.getVertexCount() == 0
            && batch.points.getVertexCount() == 0);
}

void test_render_groups() {
    using namespace Constants::Graphics;
    std::vector<std::string> ids = {"Sun", "Earth"};
    add_numbered(ids, "c-", 100);
    add_numbered(ids, "a-", 200);
    add_numbered(ids, "b-", 100);
    add_numbered(ids, "moonlet-", 36);  // numbered in sequence: a population
    const Bodies bodies = make_bodies(ids);
    {
        // Largest first, then by name, coloured by row; everything else is "Named"
        const RenderGroups groups = make_groups(bodies);
        const auto& table = groups.groups();
        CHECK(groups.legend() == std::vector<uint32_t>({0, 1, 2, 3}));
        CHECK(table.size() == 5);
        CHECK(table[0].name == "a" && table[1].name == "b" && table[2].name == "c");
        CHECK(table[3].name == "moonlet" && table[4].name == "Named");
        CHECK(table[0].count == 200 && table[1].count == 100 && table[3].count == 36);
        CHECK(table[4].count == 2 && !table[4].in_legend && table[0].in_legend);
        for (uint32_t k = 0; k < 4; k++) {
            CHECK(table[k].color == GROUP_PALETTE[k] && table[k].brightness == 1.f);
        }
        CHECK(table[4].color == NAMED_BODY_COLOR);
        CHECK(groups.of_body()[0] == 4 && groups.of_body()[1] == 4);
        CHECK(groups.of_body()[2] == 2 && groups.of_body()[102] == 0 && groups.of_body()[302] == 1);
        CHECK(groups.of_body()[402] == 3);
        CHECK(groups.unmatched_styles().empty());
        CHECK(groups.visibility() == std::vector<uint8_t>(5, 1));
    }
    {
        // A styled row keeps its palette slot; an exact id beats its population's style; styles
        // of named bodies get groups of their own, in order of first appearance
        const RenderGroups::Styles styles = {{"b", style(sf::Color::Red, 0.5f)},
                {"a-7", style(sf::Color::Blue)}, {"Earth", style(sf::Color::Green, 2.f)},
                {"Sun", style(sf::Color::Yellow)}, {"Pluto", style(sf::Color::Cyan)},
                {"x-3", style(sf::Color::Cyan)}};
        const RenderGroups groups = make_groups(bodies, styles);
        const auto& table = groups.groups();
        CHECK(table.size() == 8);
        CHECK(table[1].name == "b" && table[1].color == sf::Color::Red);
        CHECK(table[1].brightness == 0.5f);
        CHECK(table[0].color == GROUP_PALETTE[0] && table[2].color == GROUP_PALETTE[2]);
        CHECK(table[5].name == "Sun" && table[6].name == "Earth" && table[7].name == "a-7");
        CHECK(table[6].color == sf::Color::Green && table[6].brightness == 2.f);
        CHECK(!table[5].in_legend && !table[7].in_legend);
        CHECK(table[0].count == 199 && table[7].count == 1 && table[4].count == 0);
        CHECK(groups.of_body()[0] == 5 && groups.of_body()[1] == 6);
        CHECK(groups.of_body()[102 + 7] == 7 && groups.of_body()[102 + 8] == 0);
        CHECK(groups.unmatched_styles() == std::vector<std::string>({"Pluto", "x-3"}));
    }
}

void test_other_group() {
    using namespace Constants::Graphics;
    std::vector<std::string> ids;
    for (uint32_t k = 0; k < 10; k++) {
        add_numbered(ids, "p" + std::to_string(k) + "_", 100 + 10 * k);
    }
    ids.push_back("Sun");
    const Bodies bodies = make_bodies(ids);
    const RenderGroups groups =
            make_groups(bodies, {{"p0", style(sf::Color::Red)}, {"p9", style(sf::Color::Blue)}});
    const auto& table = groups.groups();
    // p9 (the largest) to p2 have rows of their own, p1 and p0 are "Other", whose style is lost
    CHECK(groups.legend().size() == LEGEND_GROUPS_MAX + 1 && table.size() == 10);
    CHECK(table[0].name == "p9" && table[0].color == sf::Color::Blue);
    CHECK(table[7].name == "p2" && table[7].color == GROUP_PALETTE[7]);
    CHECK(table[8].name == "Other" && table[8].color == OTHER_GROUP_COLOR);
    CHECK(table[8].count == 100 + 110 && table[8].in_legend);
    CHECK(table[9].name == "Named" && table[9].count == 1);
    CHECK(groups.of_body()[0] == 8 && groups.of_body()[100] == 8 && groups.of_body()[210] == 7);
    CHECK(groups.unmatched_styles().empty());
}

// Styles beyond the table's room fall back to the default group
void test_group_capacity() {
    using namespace Constants::Graphics;
    std::vector<std::string> ids;
    RenderGroups::Styles styles;
    for (uint32_t k = 0; k < MAX_RENDER_GROUPS + 2; k++) {
        ids.push_back("star" + std::to_string(k) + "-1");  // each in an id group of its own
        styles.emplace(ids.back(), style(sf::Color::Red));
    }
    const Bodies bodies = make_bodies(ids);
    const RenderGroups groups = make_groups(bodies, styles);
    CHECK(groups.groups().size() == MAX_RENDER_GROUPS);
    CHECK(groups.legend().empty() && groups.groups()[0].name == "Named");
    const auto& of_body = groups.of_body();
    CHECK(of_body[0] == 1 && of_body[MAX_RENDER_GROUPS - 2] == MAX_RENDER_GROUPS - 1);
    CHECK(of_body[MAX_RENDER_GROUPS - 1] == 0 && of_body[MAX_RENDER_GROUPS] == 0);
    CHECK(groups.groups()[0].count == 3);
    CHECK(groups.unmatched_styles().empty());
}

void test_visibility() {
    std::vector<std::string> ids = {"Sun"};
    add_numbered(ids, "a-", 300);
    add_numbered(ids, "b-", 200);
    add_numbered(ids, "c-", 100);
    const Bodies bodies = make_bodies(ids);
    RenderGroups groups = make_groups(bodies, {{"c", style(sf::Color::Red, 0.f)}});
    using V = std::vector<uint8_t>;
    CHECK(groups.visibility() == V({1, 1, 0, 1}));  // brightness 0: hidden
    CHECK(groups.toggle(0) && !groups.groups()[0].visible);
    CHECK(groups.visibility() == V({0, 1, 0, 1}));
    CHECK(groups.toggle(0) && groups.visibility() == V({1, 1, 0, 1}));
    CHECK(!groups.toggle(3) && !groups.toggle(99));  // not legend rows
    CHECK(groups.solo(1) && groups.visibility() == V({0, 1, 0, 1}));
    CHECK(!groups.groups()[2].visible && groups.groups()[3].visible);
    CHECK(!groups.solo(1) && !groups.solo(5));
    CHECK(groups.show_all() && groups.visibility() == V({1, 1, 0, 1}));
    CHECK(!groups.show_all());

    // The shader's table: unit luminance, 0 brightness while hidden, zeros past the groups
    groups.toggle(1);
    const auto table = style_table(groups.groups());
    CHECK(table.size() == Constants::Graphics::MAX_RENDER_GROUPS);
    const auto luminance = [](sf::Glsl::Vec4 v) {
        return Colors::luminance({v.x, v.y, v.z});
    };
    CHECK_NEAR(luminance(table[0]), 1.0, 1e-6);
    CHECK_NEAR(luminance(table[2]), 1.0, 1e-6);
    CHECK(table[0].w == 1.f && table[1].w == 0.f && table[2].w == 0.f && table[3].w == 1.f);
    CHECK(std::all_of(table.begin() + 4, table.end(), [](sf::Glsl::Vec4 v) {
        return v.x == 0.f && v.y == 0.f && v.z == 0.f && v.w == 0.f;
    }));
}

// A group's radius and albedo scale its bodies' light: (radius / reference radius)^2, and while
// stars light the scene its albedo over the default one, which a body without one reflects by;
// times its brightness in the shader's table, nothing while hidden; groups without them, and the
// default group, as they were
void test_group_light() {
    std::vector<std::string> ids = {"Sun"};
    add_numbered(ids, "ring-", 300);
    add_numbered(ids, "dust-", 200);
    add_numbered(ids, "belt-", 100);
    const Bodies bodies = make_bodies(ids);
    Style ring = style(sf::Color::White, 0.5f);
    ring.radius_m = 2.5e4;
    ring.albedo = 0.6;
    Style dust = style(sf::Color::Red);
    dust.albedo = 0.03;
    RenderGroups groups = make_groups(bodies, {{"ring", ring}, {"dust", dust}});
    CHECK(groups.groups()[0].radius_m == 2.5e4 && groups.groups()[0].albedo == 0.6);
    CHECK(!groups.groups()[1].radius_m && groups.groups()[1].albedo == 0.03);
    CHECK(!groups.groups()[2].radius_m && !groups.groups()[2].albedo);
    const auto light = [&groups](size_t group) { return style_table(groups.groups())[group].w; };
    // Before set_light(): as styled
    CHECK(light(0) == 0.5f && light(1) == 1.f && light(2) == 1.f && light(3) == 1.f);
    // Glowing (no star, or the camera's light): the radius alone
    groups.set_light(1e5, false);
    CHECK_NEAR(light(0), 0.5 * 0.0625, 1e-7);
    CHECK(light(1) == 1.f && light(2) == 1.f && light(3) == 1.f);
    // Lit by stars: the albedo too
    groups.set_light(1e5, true);
    CHECK_NEAR(light(0), 0.5 * 0.0625 * 0.6 / Lighting::DEFAULT_ALBEDO, 1e-7);
    CHECK_NEAR(light(1), 0.03 / Lighting::DEFAULT_ALBEDO, 1e-7);
    CHECK(light(2) == 1.f && light(3) == 1.f);
    // Another reference radius, and hidden
    groups.set_light(2.5e4, false);
    CHECK(light(0) == 0.5f);
    groups.toggle(0);
    CHECK(light(0) == 0.f);
    CHECK(groups.groups()[0].light == 1.f);
}

void test_trail_segments() {
    std::array<uint8_t, 256> visible{};
    visible[0] = 1;  // group 1 hidden
    // Where each body was, where it is, its group, and whether it draws a segment
    struct Move {
        sf::Vector2f from, to;
        uint8_t group;
        bool segment;
    };
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const std::vector<Move> moves = {{{10.f, 10.f}, {10.5f, 10.f}, 0, false},  // under 1 px
            {{10.f, 10.f}, {11.f, 10.f}, 0, true},
            {{0.f, 0.f}, {4000.f, 500.f}, 0, true},  // 4031 px
            {{0.f, 0.f}, {4096.f, 100.f}, 0, false},  // over 4096 px
            {{-2e5f, 0.f}, {-2e5f + 10.f, 0.f}, 0, false},  // outside the guard box
            {{nan, 0.f}, {5.f, 5.f}, 0, false},
            {{0.f, 0.f}, {5.f, std::numeric_limits<float>::infinity()}, 0, false},
            {{0.f, 0.f}, {50.f, 50.f}, 1, false},  // hidden
            {{100.f, 100.f}, {90.f, 120.f}, 0, true},
            {{30.f, 30.f}, {60.f, 30.f}, 0, false}};  // with a radius: its world trail instead
    sf::VertexArray bodies(sf::PrimitiveType::Points, moves.size());
    std::vector<sf::Vector2f> previous;
    for (size_t i = 0; i < moves.size(); i++) {
        bodies[i].position = moves[i].to;
        bodies[i].texCoords = {3.f * i, -4.f};
        BodyVertex::set_group(bodies[i], moves[i].group);
        previous.push_back(moves[i].from);
    }
    BodyVertex::set_highlight(bodies[8], true);
    BodyVertex::set_depth(bodies[9], 0x3f00 | BodyVertex::SIZED);
    sf::VertexArray segments(sf::PrimitiveType::Lines);
    segments.append({});  // appended to
    append_trail_segments(bodies, visible, previous, segments);
    CHECK(segments.getVertexCount() == 7);
    const auto is_segment = [&](size_t s, size_t i) {
        const sf::Vertex& a = segments[1 + 2 * s];
        const sf::Vertex& b = segments[2 + 2 * s];
        return a.position == moves[i].from && b.position == moves[i].to
               && a.color == bodies[i].color && b.color == bodies[i].color
               && a.texCoords == bodies[i].texCoords && b.texCoords == bodies[i].texCoords;
    };
    CHECK(is_segment(0, 1) && is_segment(1, 2) && is_segment(2, 8));
    CHECK(BodyVertex::highlighted(segments[5]) && BodyVertex::highlighted(segments[6]));
    // Every body's position is kept, hidden ones' included
    bool kept = true;
    for (size_t i = 0; i < moves.size(); i++) {
        kept &= previous[i] == moves[i].to;
    }
    CHECK(kept);
}

// Speed and Doppler's texture coordinates: the speed relative to the reference velocity into x,
// or the velocity along the line of sight into y, receding positive, from the eye in perspective
// and along the view axis in orthographic
void test_write_velocities() {
    using Kind = Projection::Kind;
    // Looking down the z axis from (0, 0, 10)
    const auto looking_down = [](Kind kind) {
        return Projection{.kind = kind, .eye = {0.0, 0.0, 10.0}, .right = {1.0, 0.0, 0.0},
                .down = {0.0, -1.0, 0.0}, .forward = {0.0, 0.0, -1.0}, .scale = 100.0,
                .axis_px = {50.0, 50.0}, .near_m = 0.01, .reference_scale = 10.0};
    };
    const Vector reference(1e3, -2e3, 5e2);
    // On the view axis moving away, towards the eye and across; off it, moving out sideways
    // (receding in perspective only); at the eye
    const std::vector<Vector> positions = {{}, {}, {}, {10.0, 0.0, 0.0}, {0.0, 0.0, 10.0}};
    std::vector<Vector> velocities;
    for (const Vector v : {Vector(0.0, 0.0, -30.0), Vector(0.0, 0.0, 40.0), Vector(3.0, 4.0, 0.0),
                 Vector(10.0, 0.0, 0.0), Vector(0.0, 0.0, -7.0)}) {
        velocities.push_back(v + reference);
    }
    const std::vector<float> speeds = {30.f, 40.f, 5.f, 10.f, 7.f};
    const std::vector<float> perspective = {30.f, -40.f, 0.f, std::sqrt(50.f), 0.f};
    const std::vector<float> orthographic = {30.f, -40.f, 0.f, 0.f, 7.f};
    for (const Kind kind : {Kind::PERSPECTIVE, Kind::ORTHOGRAPHIC}) {
        const std::vector<float>& receding =
                kind == Kind::PERSPECTIVE ? perspective : orthographic;
        // The speeds, then the lines of sight, each leaving the other coordinate
        sf::VertexArray bodies(sf::PrimitiveType::Points, positions.size());
        write_velocities(bodies, looking_down(kind), positions.data(), velocities.data(),
                reference, false);
        bool speeds_written = true;
        for (size_t i = 0; i < positions.size(); i++) {
            speeds_written &= std::abs(bodies[i].texCoords.x - speeds[i]) < 1e-4f
                              && bodies[i].texCoords.y == 0.f;
        }
        write_velocities(bodies, looking_down(kind), positions.data(), velocities.data(),
                reference, true);
        bool receding_written = true;
        for (size_t i = 0; i < positions.size(); i++) {
            receding_written &= std::abs(bodies[i].texCoords.x - speeds[i]) < 1e-4f
                                && std::abs(bodies[i].texCoords.y - receding[i]) < 1e-4f;
        }
        CHECK(speeds_written && receding_written);
    }

    // Many bodies through a turned camera whose positions are taken from an origin, in the loops'
    // vectors and their remainders: as one body through Projection::line_of_sight()
    std::mt19937 rng(3);
    std::uniform_real_distribution<double> uniform(-1.0, 1.0);
    const Vector forward = Vector(0.3, -0.5, -0.8).normalized();
    const Vector right = Vector(0.0, 0.0, 1.0).cross(forward).normalized();
    for (const Kind kind : {Kind::PERSPECTIVE, Kind::ORTHOGRAPHIC}) {
        const Projection turned = {.kind = kind, .origin = {3e11, 2e11, -1e11},
                .eye = {1e11, -3e11, 4e11}, .right = right,
                .down = forward.cross(right), .forward = forward, .scale = 1000.0,
                .axis_px = {800.0, 450.0}, .near_m = 1e8, .reference_scale = 1e-9};
        const uint64_t n = 37;
        std::vector<Vector> random_positions, random_velocities;
        for (uint64_t i = 0; i < n; i++) {
            random_positions.push_back(1e11 * Vector(uniform(rng), uniform(rng), uniform(rng)));
            random_velocities.push_back(3e4 * Vector(uniform(rng), uniform(rng), uniform(rng)));
        }
        sf::VertexArray bodies(sf::PrimitiveType::Points, n);
        for (const bool line_of_sight : {false, true}) {
            write_velocities(bodies, turned, random_positions.data(), random_velocities.data(),
                    reference, line_of_sight);
        }
        bool agree = true;
        for (uint64_t i = 0; i < n; i++) {
            const Vector v = random_velocities[i] - reference;
            const double receding = v.dot(turned.line_of_sight(random_positions[i]));
            agree &= std::abs(bodies[i].texCoords.x - v.length()) < 1e-6 * v.length()
                     && std::abs(bodies[i].texCoords.y - receding) < 1e-6 * v.length();
        }
        CHECK(agree);
    }
}

// The velocity scale's quantile, of drawn bodies on screen only
void test_velocity_quantile() {
    const sf::Vector2f window(100.f, 50.f);
    const std::vector<uint8_t> visible = {1, 0};
    sf::VertexArray bodies(sf::PrimitiveType::Points);
    std::vector<float> samples;
    for (int k = 1; k <= 100; k++) {
        // Speed 5 k, approaching at 4 k
        sf::Vertex vertex({10.f, 10.f}, sf::Color(), {5.f * k, -4.f * k});
        BodyVertex::set_group(vertex, 0);
        bodies.append(vertex);
    }
    CHECK(velocity_quantile(bodies, visible, window, false, samples) == 5.f * 95.f);
    CHECK(velocity_quantile(bodies, visible, window, true, samples) == 4.f * 95.f);
    // Hidden or off-screen fast bodies don't count
    for (const sf::Vector2f pos : {sf::Vector2f(10.f, 10.f), {-1.f, 10.f}, {10.f, 50.f},
                 {100.f, 10.f}}) {
        for (int k = 0; k < 100; k++) {
            sf::Vertex vertex(pos, sf::Color(), {1e6f, 1e6f});
            BodyVertex::set_group(vertex, pos == sf::Vector2f(10.f, 10.f) ? 1 : 0);
            bodies.append(vertex);
        }
    }
    const float n = static_cast<float>(bodies.getVertexCount());
    CHECK(velocity_quantile(bodies, visible, window, false, samples) == 5.f * 95.f);
    CHECK(n == 500.f && samples.size() == 100);
    // Too few on screen: none
    sf::VertexArray few(sf::PrimitiveType::Points);
    for (int k = 0; k < 15; k++) {
        few.append(bodies[k]);
        few.append(bodies[200 + k]);  // off screen
    }
    CHECK(!velocity_quantile(few, visible, window, false, samples));
    // Fewer bodies in all: once they are all on screen
    sf::VertexArray three(sf::PrimitiveType::Points);
    for (int k = 0; k < 3; k++) {
        three.append(bodies[k]);
    }
    CHECK(velocity_quantile(three, visible, window, false, samples) == 5.f * 3.f);
    three[2].position = {-1.f, 10.f};
    CHECK(!velocity_quantile(three, visible, window, false, samples));
}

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

void test_tone_curve() {
    using ToneMath::level;
    const float white = 37.f, beta = 2.f;
    CHECK_NEAR(level(white, white, beta), 1.0, 1e-6);
    CHECK(level(0.f, white, beta) == 0.f);
    bool monotonic = true;
    for (float intensity = 0.01f; intensity < 1e4f; intensity *= 1.1f) {
        monotonic &= level(intensity * 1.1f, white, beta) > level(intensity, white, beta);
    }
    CHECK(monotonic);
    CHECK(level(2.f * white, white, beta) > 1.f);
}

// A trail pixel fades to black in the fade time, whatever its brightness, linearly in display
// level; light takes it if shown at least as bright, or if it holds half a body that is, so that
// a newer trail replaces an older one; the selection's light takes it at full brightness
void test_trails() {
    using ToneMath::TrailPixel, ToneMath::trail_level, ToneMath::trail_step;
    const float white = 40.f, beta = 2.f, fade = 10.f;
    const sf::Vector3f color = Colors::unit_luminance({1.f, 0.5f, 0.2f});
    for (const float intensity : {40.f, 1.f}) {
        TrailPixel pixel = trail_step({}, intensity * color, 0.f, 0.01f, fade, white, beta);
        TrailPixel expected{intensity * color, 0.f, false};
        CHECK(pixel == expected);
        const float start = trail_level(pixel, fade, white, beta);
        for (int k = 0; k < 3; k++) {
            pixel = trail_step(pixel, {}, 0.f, 1.f, fade, white, beta);
        }
        expected.age = 3.f;
        CHECK(pixel == expected);
        CHECK_NEAR(trail_level(pixel, fade, white, beta), 0.7f * start, 1e-6);
        pixel = trail_step(pixel, {}, 0.f, 6.5f, fade, white, beta);
        CHECK(trail_level(pixel, fade, white, beta) > 0.f);
        CHECK(trail_step(pixel, {}, 0.f, 0.5f, fade, white, beta) == TrailPixel{});
    }
    const TrailPixel lit{color, 2.f, false};
    CHECK(trail_step(lit, {}, 0.f, 0.f, fade, white, beta) == lit);  // paused
    // A body's light at 0.9 of its level, then: over half of a body of another colour takes it,
    // under half doesn't, and neither does the same colour (a trail overlapping itself in a bend)
    const TrailPixel old{color, 0.f, false};
    const sf::Vector3f blue = Colors::unit_luminance({0.2f, 0.4f, 1.f});
    // ...over the old light as it shows now, as far as it leaves it uncovered
    const float now = beta * std::sinh(0.9f * ToneMath::level(1.f, white, beta)
                                       * std::asinh(white / beta));
    const TrailPixel taken = trail_step(old, 0.6f * blue, 0.f, 1.f, fade, white, beta);
    const TrailPixel kept{color, 1.f, false};
    const sf::Vector3f off = taken.light - (0.6f * blue + 0.4f * now * color);
    CHECK(taken.age == 0.f && !taken.selected
            && std::max({std::abs(off.x), std::abs(off.y), std::abs(off.z)}) < 1e-5f);
    CHECK(trail_step(old, 0.4f * blue, 0.f, 1.f, fade, white, beta) == kept);
    CHECK(trail_step(old, 0.6f * color, 0.f, 1.f, fade, white, beta) == kept);
    // The selection, a quarter of a pixel of it: full brightness, until brighter light comes
    const sf::Vector3f select = 0.25f * color;
    const TrailPixel selected = trail_step(old, select, 0.25f, 1.f, fade, white, beta);
    const TrailPixel expected_selected{select, 0.f, true};
    CHECK(selected == expected_selected);
    CHECK_NEAR(trail_level(trail_step(selected, {}, 0.f, 1.f, fade, white, beta), fade, white,
                       beta),
            0.9, 1e-6);
    CHECK(trail_step(selected, 30.f * color, 0.f, 1.f, fade, white, beta).light == 30.f * color);
    CHECK(trail_step(selected, 20.f * color, 0.f, 1.f, fade, white, beta).selected);
    // As the tonemap shows a trail pixel: its light in its hue at the pixel's level, light above
    // the white point at the white point, nothing from the fade time on
    for (const float intensity : {3.f, 100.f}) {
        for (const float age : {0.f, 2.5f, 9.f}) {
            const sf::Vector3f shown =
                    ToneMath::trail_light(intensity * color, age, fade, white, beta);
            CHECK_NEAR(ToneMath::level(Colors::luminance(shown), white, beta),
                    trail_level({intensity * color, age, false}, fade, white, beta), 1e-5);
            CHECK_NEAR(shown.x / shown.z, color.x / color.z, 1e-5);
        }
    }
    CHECK_NEAR(Colors::luminance(ToneMath::trail_light(3.f * color, 0.f, fade, white, beta)), 3.f,
            1e-5);
    CHECK_NEAR(Colors::luminance(ToneMath::trail_light(100.f * color, 0.f, fade, white, beta)),
            white, 1e-3);
    CHECK(ToneMath::trail_light(3.f * color, fade, fade, white, beta) == sf::Vector3f());
    CHECK(ToneMath::trail_light({}, 0.f, fade, white, beta) == sf::Vector3f());
}

// A world trail's line: its ends in the window, its group and highlight, the velocity its mode
// shows and its age, half its width and its light on a pixel
struct WorldLine {
    sf::Vector2f from, to;
    uint8_t group;
    bool highlighted;
    float velocity, age;
    float half_width, light;
};

std::vector<WorldLine> world_lines(const WorldTrails& trails, ColorMode mode) {
    const sf::VertexArray& segments = trails.segments();
    const bool doppler = mode == ColorMode::DOPPLER;
    std::vector<WorldLine> lines;
    for (size_t k = 0; k + 1 < segments.getVertexCount(); k += 2) {
        const sf::Vertex& a = segments[k];
        const sf::Vertex& b = segments[k + 1];
        lines.push_back({a.position, b.position, BodyVertex::group(b), BodyVertex::highlighted(b),
                doppler ? b.texCoords.y : b.texCoords.x, doppler ? b.texCoords.x : b.texCoords.y,
                a.texCoords.x, a.texCoords.y});
    }
    return lines;
}

// Looking down the z axis from 100 m above `under`, which is at window pixel (400, 300): at 1 px/m
// in orthographic, with a focal length of 100 px and the near plane 1 m away in perspective
Projection top_view(Projection::Kind kind, Vector under = {}) {
    using Kind = Projection::Kind;
    return {.kind = kind, .eye = under + Vector(0.0, 0.0, 100.0), .right = {1.0, 0.0, 0.0},
            .down = {0.0, -1.0, 0.0}, .forward = {0.0, 0.0, -1.0},
            .scale = kind == Kind::PERSPECTIVE ? 100.0 : 1.0, .axis_px = {400.0, 300.0},
            .near_m = 1.0, .reference_scale = 1.0};
}

// Bodies through a projection as WorldTrails::build() takes them: splats 1 px wide
Disc::View looks(const Projection& projection) {
    return {.projection = projection, .body_diameter_px = 1.0};
}

bool near_point(sf::Vector2f a, sf::Vector2f b, float tolerance = 1e-3f) {
    return std::abs(a.x - b.x) <= tolerance && std::abs(a.y - b.y) <= tolerance;
}

// World trails: a sample a frame at least WORLD_TRAIL_SAMPLE_INTERVAL apart, none while paused,
// kept for the fade time; drawn newest first up to the phosphor's last start, which takes a
// sample, and not once that faded; the velocities and the selection as they were; cut at the near
// plane and clipped to the window; a body no longer tracked keeps its trail until it fades;
// following moves them; trails off forgets them; many trails share WORLD_TRAIL_SAMPLES_MAX,
// further apart
void test_world_trails() {
    using namespace Constants::Graphics;
    using Kind = Projection::Kind;
    const sf::Vector2f window(800.f, 600.f);
    const float margin = 3.f;
    const uint32_t n = 4;
    std::vector<Vector> positions(n), velocities(n);
    sf::VertexArray vertices(sf::PrimitiveType::Points, n);
    for (uint32_t i = 0; i < n; i++) {
        BodyVertex::set_group(vertices[i], static_cast<uint8_t>(i));
    }
    Vector reference;
    WorldTrails trails;
    const auto frame = [&](double frame_time_s, double fade_s, ColorMode mode = ColorMode::GROUPS,
                               const Projection& projection = top_view(Kind::ORTHOGRAPHIC)) {
        trails.update(vertices, {.positions = positions.data(), .velocities = velocities.data(),
                .reference = reference, .frame_time_s = frame_time_s, .fade_s = fade_s});
        trails.build(vertices, looks(projection), window, margin, mode, {});
        return world_lines(trails, mode);
    };
    const auto max_age = [](const std::vector<WorldLine>& lines) {
        float oldest = 0.f;
        for (const WorldLine& line : lines) {
            oldest = std::max(oldest, line.age);
        }
        return oldest;
    };

    // Body 1 moves 1 m a frame of 10 ms along x, at (3, 4, -12) m/s against (0, 0, -1): 13 m/s,
    // 12 receding, its last samples highlighted. The phosphor draws its trail until it starts anew.
    trails.track({1});
    velocities[1] = {3.0, 4.0, -13.0};
    reference = {0.0, 0.0, -1.0};
    std::vector<WorldLine> lines;
    for (int k = 0; k <= 150; k++) {
        positions[1] = {1.0 * k, 0.0, 0.0};
        BodyVertex::set_highlight(vertices[1], k > 140);
        lines = frame(0.01, 1.0);
        CHECK(lines.empty());
    }
    // Then it shows up to that frame, newest first and continuous, for the fade time
    trails.restart();
    positions[1] = {151.0, 0.0, 0.0};
    lines = frame(0.01, 1.0);
    bool ordered = true, continuous = true;
    for (size_t k = 1; k < lines.size(); k++) {
        ordered &= lines[k].age >= lines[k - 1].age;
        continuous &= lines[k].to == lines[k - 1].from;
    }
    CHECK(lines.size() >= 99 && lines.size() <= 101 && ordered && continuous);
    CHECK(near_point(lines.front().to, {551.f, 300.f}) && lines.front().age == 0.f
            && near_point(lines.front().from, {550.f, 300.f}) && lines.front().group == 1);
    CHECK(lines.back().age < 1.f && lines.back().age > 0.98f);
    CHECK(lines[1].highlighted && lines[10].highlighted && !lines[11].highlighted);
    for (const ColorMode mode : {ColorMode::SPEED, ColorMode::DOPPLER, ColorMode::GROUPS}) {
        lines = frame(0.0, 1.0, mode);
        const float expected = mode == ColorMode::SPEED ? 13.f : mode == ColorMode::DOPPLER ? 12.f
                                                                                         : 0.f;
        CHECK(lines.size() > 90 && lines[5].velocity == expected && lines[5].age > 0.f);
    }
    // Paused: nothing sampled, nothing older
    const uint64_t kept = trails.sample_count();
    const std::vector<WorldLine> paused = frame(0.0, 1.0);
    CHECK(trails.sample_count() == kept && paused.back().age == lines.back().age);
    // Following: the trails move with the view, so they stay put in the window
    trails.shift({5.0, -7.0, 0.0});
    trails.build(vertices, looks(top_view(Kind::ORTHOGRAPHIC, {5.0, -7.0, 0.0})), window, margin,
            ColorMode::GROUPS, {});
    const std::vector<WorldLine> followed = world_lines(trails, ColorMode::GROUPS);
    bool still = followed.size() == paused.size();
    for (size_t k = 0; still && k < followed.size(); k++) {
        still &= near_point(followed[k].from, paused[k].from)
                 && near_point(followed[k].to, paused[k].to);
    }
    CHECK(still);
    // ...and seen by the same camera, they move by as much
    trails.build(vertices, looks(top_view(Kind::ORTHOGRAPHIC)), window, margin, ColorMode::GROUPS,
            {});
    const std::vector<WorldLine> moved = world_lines(trails, ColorMode::GROUPS);
    const sf::Vector2f by(5.f, 7.f);
    CHECK(moved.size() == paused.size() && near_point(moved[3].from, paused[3].from + by)
            && near_point(moved[3].to, paused[3].to + by));
    trails.shift({-5.0, 7.0, 0.0});
    // As the body moves on, nothing newer than the restart; aged, and gone in the fade time
    for (int k = 152; k <= 260; k++) {
        positions[1] = {1.0 * k, 0.0, 0.0};
        lines = frame(0.01, 1.0);
        if (k == 201) {
            CHECK(lines.size() >= 49 && lines.size() <= 51
                    && near_point(lines.front().to, {551.f, 300.f})
                    && std::abs(lines.front().age - 0.5f) < 1e-3f);
            // Kept from the frame the phosphor started (the view the same), as drawn anew
            const Projection ortho = top_view(Kind::ORTHOGRAPHIC);
            trails.build(vertices, looks(ortho), window, margin + 1.f, ColorMode::GROUPS, {});
            trails.build(vertices, looks(ortho), window, margin, ColorMode::GROUPS, {});
            const std::vector<WorldLine> anew = world_lines(trails, ColorMode::GROUPS);
            bool same = anew.size() == lines.size();
            for (size_t i = 0; same && i < anew.size(); i++) {
                same &= anew[i].from == lines[i].from && anew[i].to == lines[i].to
                        && anew[i].age == lines[i].age;
            }
            CHECK(same);
        }
    }
    CHECK(lines.empty() && trails.sample_count() > 90);

    // Body 1 no longer tracked keeps its trail, up to then, until it fades; body 0 starts one
    const auto restarted = [&](const Projection& projection) {
        trails.restart();
        return frame(0.01, 1.0, ColorMode::GROUPS, projection);
    };
    const auto of_body = [](const std::vector<WorldLine>& from, uint8_t group) {
        return std::count_if(from.begin(), from.end(),
                [group](const WorldLine& line) { return line.group == group; });
    };
    trails.track({0});
    for (int k = 261; k <= 310; k++) {
        positions[0] = {0.0, k - 261.0, 0.0};
        positions[1] = {1.0 * k, 0.0, 0.0};
        frame(0.01, 1.0);
    }
    lines = restarted(top_view(Kind::ORTHOGRAPHIC));
    CHECK(of_body(lines, 1) >= 45 && of_body(lines, 1) <= 52 && of_body(lines, 0) >= 45
            && of_body(lines, 0) <= 52);
    for (int k = 312; k <= 362; k++) {
        positions[0] = {0.0, k - 261.0, 0.0};
        frame(0.01, 1.0);
    }
    lines = restarted(top_view(Kind::ORTHOGRAPHIC));
    CHECK(of_body(lines, 1) == 0 && of_body(lines, 0) >= 99 && trails.sample_count() <= 103);

    // In perspective, a line cut where it crosses the near plane (1 m from the eye), and none
    // behind it; in orthographic, clipped to the window grown by the margin
    trails.track({2});
    const Projection perspective = top_view(Kind::PERSPECTIVE);
    positions[2] = {0.001, 0.0, 0.0};
    restarted(perspective);
    positions[2] = {0.001, 0.0, 200.0};
    lines = restarted(perspective);
    CHECK(of_body(lines, 2) == 1 && near_point(lines[0].from, {400.001f, 300.f})
            && near_point(lines[0].to, {400.1f, 300.f}));
    positions[2] = {0.001, 0.0, 300.0};
    CHECK(of_body(restarted(perspective), 2) == 1);
    positions[2] = {-2000.0, 50.0, 0.0};
    restarted(top_view(Kind::ORTHOGRAPHIC));
    positions[2] = {2000.0, 50.0, 0.0};
    lines = restarted(top_view(Kind::ORTHOGRAPHIC));
    CHECK(lines[0].group == 2 && near_point(lines[0].from, {-margin, 250.f})
            && near_point(lines[0].to, {window.x + margin, 250.f}));

    // Trails off: every trail forgotten; back on, they start anew
    frame(0.01, 0.0);
    CHECK(trails.sample_count() == 0);
    CHECK(restarted(top_view(Kind::ORTHOGRAPHIC)).empty() && trails.sample_count() == 1);

    // Frames of 1 ms: a sample every WORLD_TRAIL_SAMPLE_INTERVAL (4 ms)
    WorldTrails fast;
    fast.track({3});
    for (int k = 0; k < 100; k++) {
        fast.update(vertices, {.positions = positions.data(), .velocities = velocities.data(),
                .reference = {}, .frame_time_s = 0.001, .fade_s = 1.0});
    }
    CHECK(fast.sample_count() >= 20 && fast.sample_count() <= 26);
    // The camera moving every frame of 1 ms, the phosphor starting anew each time: the newest
    // sample moves up to the body, and the trail still spans the fade time; paused, as many
    // restarts keep it as it was
    WorldTrails turning;
    turning.track({3});
    const auto turned = [&](double frame_time_s) {
        turning.restart();
        turning.update(vertices, {.positions = positions.data(), .velocities = velocities.data(),
                .reference = {}, .frame_time_s = frame_time_s, .fade_s = 1.0});
        turning.build(vertices, looks(top_view(Kind::ORTHOGRAPHIC)), window, margin,
                ColorMode::GROUPS, {});
        return world_lines(turning, ColorMode::GROUPS);
    };
    for (int k = 0; k <= 1500; k++) {
        positions[3] = {0.1 * k, 50.0, 0.0};
        lines = turned(0.001);
    }
    CHECK(near_point(lines.front().to, {550.f, 250.f}) && lines.front().age == 0.f
            && max_age(lines) > 0.99f && max_age(lines) < 1.f
            && turning.sample_count() <= 1.0 / 0.004 + 2);
    std::vector<WorldLine> still_paused;
    for (int k = 0; k < 1000; k++) {
        still_paused = turned(0.0);
    }
    bool kept_paused = still_paused.size() == lines.size();
    for (size_t k = 0; kept_paused && k < lines.size(); k++) {
        kept_paused = still_paused[k].from == lines[k].from && still_paused[k].to == lines[k].to
                      && still_paused[k].age == lines[k].age;
    }
    CHECK(kept_paused);

    // 600 trails of 30 s: WORLD_TRAIL_SAMPLES_MAX samples in all, far enough apart to span it
    const uint32_t many = 600;
    std::vector<Vector> many_positions(many), many_velocities(many);
    sf::VertexArray many_vertices(sf::PrimitiveType::Points, many);
    std::vector<uint32_t> all(many);
    std::iota(all.begin(), all.end(), 0u);
    WorldTrails crowded;
    crowded.track(all);
    for (int k = 0; k < 2000; k++) {
        for (uint32_t i = 0; i < many; i++) {
            many_positions[i] = {0.01 * k, 0.1 * i, 0.0};
        }
        if (k == 1999) {
            crowded.restart();
        }
        crowded.update(many_vertices, {.positions = many_positions.data(),
                .velocities = many_velocities.data(), .reference = {}, .frame_time_s = 0.02,
                .fade_s = 30.0});
    }
    crowded.build(many_vertices, looks(top_view(Kind::ORTHOGRAPHIC)), window, margin,
            ColorMode::GROUPS, {});
    const float oldest = max_age(world_lines(crowded, ColorMode::GROUPS));
    CHECK(crowded.sample_count() <= WORLD_TRAIL_SAMPLES_MAX && oldest > 29.f && oldest < 30.f);
}

// World trails' cues: every line's newer end with the depth code of its sample's distance from the
// eye (at least its body's radius away; in orthographic its depth behind the front plane), its
// older end with its own (neutral codes while they aren't worked out: Cue::Depth::active), and
// there the line's width and light: a body's without a radius its splat's and its vertex's, none
// if it's unlit; one's with a radius as wide as it is on screen within the limits
// (Disc::trail_radius_px()) and at full brightness
void test_world_trails_cues() {
    using Kind = Projection::Kind;
    const sf::Vector2f window(800.f, 600.f);
    std::vector<Vector> positions(3), velocities(3);
    sf::VertexArray vertices(sf::PrimitiveType::Points, 3);
    for (uint8_t i = 0; i < 3; i++) {
        BodyVertex::set_group(vertices[i], i);
    }
    BodyVertex::set_size(vertices[1], Cue::size_code(-7.f));  // a lit particle's
    WorldTrails trails;
    trails.track({0, 1, 2});
    // Body 0 has a radius of 150 m (the eye inside it, or a disc 150 px in radius in orthographic),
    // body 2 of 0.1 m (a point), body 1 none; they move along x, 100 m below the eye
    const std::vector<Cue::SizedBody> sized{
            {.index = 0, .size_code = Cue::size_code(4.f), .size_log2 = 4.f, .radius_m = 150.0},
            {.index = 2, .size_code = Cue::size_code(-3.f), .size_log2 = -3.f, .radius_m = 0.1}};
    const auto update = [&] {
        trails.update(vertices, {.positions = positions.data(), .velocities = velocities.data(),
                .reference = {}, .frame_time_s = 0.01, .fade_s = 1.0, .sized = sized});
    };
    for (int k = 0; k <= 50; k++) {
        positions[0] = {2.0 * k, 0.0, 0.0};
        positions[1] = {-3.0 * k, 0.0, 0.0};
        positions[2] = {-2.0 * k, 1.0, 0.0};
        update();
    }
    trails.restart();
    update();
    const auto check_lines = [&](const Projection& projection, const Cue::Depth& cue,
                                     double diameter_px = 1.0) {
        const Disc::View view{.projection = projection, .body_diameter_px = diameter_px};
        trails.build(vertices, view, window, 3.f, ColorMode::GROUPS, cue);
        const sf::VertexArray& lines = trails.segments();
        // A line end's sample, from its window position: 1 px a metre at the plane's depth
        const auto camera = [&](const sf::Vertex& end) {
            return Vector(end.position.x - 400.0, 300.0 - end.position.y, 100.0);
        };
        const double radii_m[3] = {150.0, 0.0, 0.1};
        const auto expected_depth = [&](const sf::Vertex& end) {
            return cue.active ? cue.code(camera(end), radii_m[BodyVertex::group(end)])
                              : Cue::DEPTH_NEUTRAL;
        };
        const auto splat_px = static_cast<float>(diameter_px);
        const float half_widths[3] = {
                std::max(Constants::Graphics::TRAIL_WIDTH_MAX_PX, splat_px) / 2.f, splat_px / 2.f,
                splat_px / 2.f};
        const float lights[3] = {-1.f, std::exp2(-7.f), -1.f};
        bool all = lines.getVertexCount() > 280;
        for (size_t k = 0; k + 1 < lines.getVertexCount(); k += 2) {
            const sf::Vertex& older = lines[k];
            const sf::Vertex& newer = lines[k + 1];
            const uint8_t body = BodyVertex::group(newer);
            all &= BodyVertex::depth(newer) == expected_depth(newer)
                   && BodyVertex::depth(older) == expected_depth(older)
                   && BodyVertex::size(newer) == Cue::SIZE_NEUTRAL
                   && older.texCoords.x == half_widths[body]
                   && std::abs(older.texCoords.y / lights[body] - 1.f) < 1e-6f;
        }
        return all;
    };
    CHECK(check_lines(top_view(Kind::PERSPECTIVE), Cue::depth(100.0, true)));
    CHECK(check_lines(top_view(Kind::PERSPECTIVE), Cue::depth(100.0, false)));
    CHECK(check_lines(top_view(Kind::ORTHOGRAPHIC), Cue::Depth{}));
    CHECK(check_lines(top_view(Kind::ORTHOGRAPHIC), Cue::orthographic_depth(100.0, 50.0)));
    // A new view of the depths draws them anew, and so does another size of the splats
    CHECK(check_lines(top_view(Kind::PERSPECTIVE), Cue::depth(50.0, true)));
    CHECK(check_lines(top_view(Kind::ORTHOGRAPHIC), Cue::Depth{}, 4.0));
    CHECK(check_lines(top_view(Kind::ORTHOGRAPHIC), Cue::Depth{}, 9.0));
    // An unlit particle leaves no trail, which would hide others, but for the selection's
    const auto particle_shows = [&](uint8_t size, bool highlighted) {
        BodyVertex::set_size(vertices[1], size);
        BodyVertex::set_highlight(vertices[1], highlighted);
        trails.restart();
        update();
        trails.build(vertices, {.projection = top_view(Kind::ORTHOGRAPHIC),
                .body_diameter_px = 1.0}, window, 3.f, ColorMode::GROUPS, {});
        const std::vector<WorldLine> lines = world_lines(trails, ColorMode::GROUPS);
        return std::any_of(lines.begin(), lines.end(),
                [](const WorldLine& line) { return line.group == 1; });
    };
    CHECK(particle_shows(Cue::size_code(-7.f), false) && !particle_shows(Cue::SIZE_DARK, false)
            && particle_shows(Cue::SIZE_DARK, true));
}

// The trails of the bodies with a radius: drawn every frame up to where they are, whatever the
// phosphor does, also between samples and as a run pauses, while those that stand in for its show
// up to its last start; as wide as the body is on screen where it was, and at full brightness
// whatever its light, a black hole's too; all of it gone in the fade time
void test_world_trails_sized() {
    using Kind = Projection::Kind;
    const sf::Vector2f window(800.f, 600.f);
    std::vector<Vector> positions(2), velocities(2);
    sf::VertexArray vertices(sf::PrimitiveType::Points, 2);
    BodyVertex::set_group(vertices[0], 0);
    BodyVertex::set_group(vertices[1], 1);
    // Body 0 has a radius of 2 m, 2 px on the plane; body 1 none
    std::vector<Cue::SizedBody> sized{
            {.index = 0, .size_code = Cue::SIZE_NEUTRAL, .size_log2 = 0.f, .radius_m = 2.0}};
    const auto of_body = [](const std::vector<WorldLine>& lines, uint8_t group) {
        std::vector<WorldLine> its;
        std::copy_if(lines.begin(), lines.end(), std::back_inserter(its),
                [group](const WorldLine& line) { return line.group == group; });
        return its;
    };
    WorldTrails trails;
    trails.track({0, 1});
    std::vector<WorldLine> lines;
    const auto frame = [&](double frame_time_s, double diameter_px = 1.0,
                               const Projection& projection = top_view(Kind::ORTHOGRAPHIC)) {
        trails.update(vertices, {.positions = positions.data(), .velocities = velocities.data(),
                .reference = {}, .frame_time_s = frame_time_s, .fade_s = 1.0, .sized = sized});
        trails.build(vertices, {.projection = projection, .body_diameter_px = diameter_px}, window,
                5.f, ColorMode::GROUPS, {});
        lines = world_lines(trails, ColorMode::GROUPS);
    };
    const auto place = [&](double x) {
        positions[0] = {x, 0.0, 0.0};
        positions[1] = {x, 40.0, 0.0};
    };
    // A still view: body 0's trail to where it is at every frame, 2.5 ms apart, though samples are
    // due every 4 ms (from the second one on: the first goes with the body until then), and none
    // of body 1's; no sample more than they are
    bool up_to_now = true;
    for (int k = 0; k <= 200; k++) {
        place(0.5 * k);
        frame(0.0025);
        up_to_now &= of_body(lines, 1).empty();
        if (k > 1) {
            up_to_now &= !lines.empty() && lines.front().age == 0.f
                         && near_point(lines.front().to, {400.f + 0.5f * k, 300.f})
                         && near_point(lines.back().from, {400.5f, 300.f});
        }
    }
    CHECK(up_to_now && trails.sample_count() <= 2 * (0.5 / 0.004 + 2));
    CHECK(std::all_of(lines.begin(), lines.end(), [](const WorldLine& line) {
        return line.half_width == 2.f && line.light == -1.f;
    }));
    // Paused a little further on: to there too, all along no older
    const float oldest = lines.back().age;
    place(101.5);
    frame(0.0);
    CHECK(near_point(lines.front().to, {501.5f, 300.f}) && lines.back().age == oldest);
    // Another size of the splats: all of it at once; and as bright though the body gives no light
    BodyVertex::set_size(vertices[0], Cue::SIZE_DARK);
    frame(0.0, 5.0);
    CHECK(!lines.empty() && std::all_of(lines.begin(), lines.end(), [](const WorldLine& line) {
        return line.half_width == 2.5f && line.light == -1.f;
    }));
    // The camera moving: body 1's up to then, with body 0's after them; then only body 0's goes on
    trails.restart();
    frame(0.0025);
    const size_t with_both = lines.size();
    CHECK(!of_body(lines, 1).empty() && lines.front().group == 1 && lines.back().group == 0
            && near_point(of_body(lines, 1).front().to, {501.5f, 260.f}));
    for (int k = 0; k < 40; k++) {
        place(102.0 + 0.5 * k);
        frame(0.0025);
    }
    CHECK(near_point(of_body(lines, 1).front().to, {501.5f, 260.f})
            && near_point(of_body(lines, 0).front().to, {521.5f, 300.f})
            && of_body(lines, 0).size() > with_both / 2);

    // In perspective as wide as it was there: from 100 m to 25 m from the eye, 2 to 3 px in radius
    // (its limit) of 2 to 8
    trails.clear();
    for (int k = 0; k <= 30; k++) {
        positions[0] = {0.1 * k, 0.0, 2.5 * k};
        frame(0.01, 1.0, top_view(Kind::PERSPECTIVE));
    }
    bool as_wide = lines.size() == 30;
    for (size_t k = 0; k < lines.size(); k++) {
        const double d = std::hypot(100.0 - 2.5 * (30.0 - k), 0.1 * (30.0 - k));
        const double radius_px = 100.0 * 2.0 / std::sqrt(d * d - 4.0);
        as_wide &= std::abs(lines[k].half_width - std::min(radius_px, 3.0)) < 1e-5;
    }
    CHECK(as_wide && lines.front().half_width == 3.f && lines.back().half_width < 2.1f);
    // Gone once faded, the body standing still
    for (int k = 0; k < 110; k++) {
        frame(0.01);
    }
    CHECK(lines.empty());
}

// Which trails of bodies with a radius lie over which, the first over the next: the selection's,
// then the bigger bodies', and those of bodies alike by age. And a body too close on screen to the
// bigger one it goes round to be told apart from it has none: by how far apart they are, not by how
// far apart they look from here, and whatever other body passes by
void test_world_trails_apart() {
    using Kind = Projection::Kind;
    // A planet, its two moons, the second the bigger, and another planet like it, 1 px a metre
    const std::vector<Cue::SizedBody> sized{
            {.index = 0, .size_code = Cue::SIZE_NEUTRAL, .size_log2 = 0.f, .radius_m = 1.0},
            {.index = 1, .size_code = Cue::SIZE_NEUTRAL, .size_log2 = 0.f, .radius_m = 10.0},
            {.index = 2, .size_code = Cue::SIZE_NEUTRAL, .size_log2 = 0.f, .radius_m = 2.0},
            {.index = 3, .size_code = Cue::SIZE_NEUTRAL, .size_log2 = 0.f, .radius_m = 10.0}};
    std::vector<Vector> positions(4), velocities(4);
    sf::VertexArray vertices(sf::PrimitiveType::Points, 4);
    for (uint8_t i = 0; i < 4; i++) {
        BodyVertex::set_group(vertices[i], i);
    }
    // The lines after all have moved along x for 0.1 s, the moons at these offsets from the planet
    const auto lines_of = [&](Vector moon, Vector bigger_moon, double scale = 1.0) {
        WorldTrails trails;
        trails.track({0, 1, 2, 3});
        for (int k = 0; k <= 10; k++) {
            positions[1] = {static_cast<double>(k), 0.0, 0.0};
            positions[0] = positions[1] + moon;
            positions[2] = positions[1] + bigger_moon;
            positions[3] = positions[1] + Vector(0.0, 200.0, 0.0);
            trails.update(vertices, {.positions = positions.data(),
                    .velocities = velocities.data(), .reference = {}, .frame_time_s = 0.01,
                    .fade_s = 1.0, .sized = sized});
        }
        Projection view = top_view(Kind::ORTHOGRAPHIC);
        view.scale *= scale;
        trails.build(vertices, {.projection = view, .body_diameter_px = 1.0}, {800.f, 600.f}, 5.f,
                ColorMode::GROUPS, {});
        return world_lines(trails, ColorMode::GROUPS);
    };
    // The bodies in the order of their lines, each once a run of them
    const auto order = [](const std::vector<WorldLine>& lines) {
        std::vector<int> bodies;
        for (const WorldLine& line : lines) {
            if (bodies.empty() || bodies.back() != line.group) {
                bodies.push_back(line.group);
            }
        }
        return bodies;
    };
    // How bright a body's trail starts, if it has one
    const auto level = [](const std::vector<WorldLine>& lines, uint8_t body) {
        const auto its = std::find_if(lines.begin(), lines.end(),
                [body](const WorldLine& line) { return line.group == body; });
        return its != lines.end() ? std::optional(-its->light) : std::nullopt;
    };
    const Vector far_off(0.0, 50.0, 0.0);
    // The planets' in turn, 10 lines each, then the bigger moon's, then the smaller's
    const std::vector<int> planets{1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3};
    std::vector<int> expected = planets;
    expected.insert(expected.end(), {2, 0});
    std::vector<WorldLine> lines = lines_of({0.0, -30.0, 0.0}, far_off);
    CHECK(lines.size() == 40 && order(lines) == expected && level(lines, 0) == 1.f);
    // The selection's before them
    BodyVertex::set_highlight(vertices[0], true);
    expected = {0};
    expected.insert(expected.end(), planets.begin(), planets.end());
    expected.push_back(2);
    CHECK(order(lines_of({0.0, -30.0, 0.0}, far_off)) == expected);
    // Told apart from the planet from 3 px on, wholly from 8, unless it's selected: also straight
    // behind it, and as close as that to the other moon; zoomed in too
    CHECK(level(lines_of({0.0, -1.0, 0.0}, far_off), 0) == 1.f);
    BodyVertex::set_highlight(vertices[0], false);
    CHECK(!level(lines_of({0.0, -2.9, 0.0}, far_off), 0)
            && level(lines_of({0.0, -4.25, 0.0}, far_off), 0) == 0.15625f
            && level(lines_of({0.0, -5.5, 0.0}, far_off), 0) == 0.5f
            && level(lines_of({0.0, -8.0, 0.0}, far_off), 0) == 1.f);
    CHECK(level(lines_of({0.0, 0.0, 20.0}, far_off), 0) == 1.f
            && level(lines_of({0.0, -20.0, 0.0}, {0.0, -25.0, 0.0}), 0) == 1.f);
    CHECK(!level(lines_of({0.0, -20.0, 0.0}, far_off, 0.1), 0)
            && level(lines_of({0.0, -1.0, 0.0}, far_off, 10.0), 0) == 1.f);
}

// World trails while the view follows body 0, which moves 1 m a frame along x, with body 1 10 m
// above it rising 0.5 m a frame. Fixed in space, they start anew every frame the view moves and
// show the paths through space up to the bodies, continuous; in the followed selection's frame
// they move with the view (shift()), showing body 1's motion around body 0 and none of body 0's.
// clear() forgets every trail at once, and every shift: then the samples are the positions
// themselves, and a trail 1.5e11 m out, seen from an ulp away, ends on its body to the bit.
void test_world_trails_following() {
    using Kind = Projection::Kind;
    const sf::Vector2f window(800.f, 600.f);
    const float margin = 3.f;
    std::vector<Vector> positions(2), velocities(2);
    sf::VertexArray vertices(sf::PrimitiveType::Points, 2);
    BodyVertex::set_group(vertices[0], 0);
    BodyVertex::set_group(vertices[1], 1);
    const auto place = [&](int k) {
        positions[0] = {1.0 * k, 0.0, 0.0};
        positions[1] = {1.0 * k, 10.0 + 0.5 * k, 0.0};
    };
    const auto frame = [&](WorldTrails& trails, const Projection& projection) {
        trails.update(vertices, {.positions = positions.data(), .velocities = velocities.data(),
                .reference = {}, .frame_time_s = 0.01, .fade_s = 1.0});
        trails.build(vertices, looks(projection), window, margin, ColorMode::GROUPS, {});
        return world_lines(trails, ColorMode::GROUPS);
    };
    // A body's lines, newest first: continuous, from `tail` to `head`
    const auto trail_of = [](const std::vector<WorldLine>& lines, uint8_t group) {
        std::vector<WorldLine> of_body;
        std::copy_if(lines.begin(), lines.end(), std::back_inserter(of_body),
                [group](const WorldLine& line) { return line.group == group; });
        return of_body;
    };
    const auto runs = [](const std::vector<WorldLine>& lines, sf::Vector2f tail, sf::Vector2f head,
                              size_t count) {
        bool continuous = lines.size() == count;
        for (size_t k = 1; continuous && k < lines.size(); k++) {
            continuous = lines[k].to == lines[k - 1].from;
        }
        return continuous && near_point(lines.front().to, head)
               && near_point(lines.back().from, tail);
    };

    // Fixed in space: the camera's target on body 0, the trails starting anew every frame
    WorldTrails in_space;
    in_space.track({0, 1});
    std::vector<WorldLine> lines;
    for (int k = 0; k <= 50; k++) {
        place(k);
        in_space.restart();
        lines = frame(in_space, top_view(Kind::ORTHOGRAPHIC, positions[0]));
    }
    CHECK(runs(trail_of(lines, 0), {350.f, 300.f}, {400.f, 300.f}, 50));
    CHECK(runs(trail_of(lines, 1), {350.f, 290.f}, {400.f, 265.f}, 50));

    // In the followed frame: moved with the view, shown once the phosphor starts anew
    WorldTrails followed;
    followed.track({0, 1});
    for (int k = 0; k <= 50; k++) {
        place(k);
        if (k > 0) {
            followed.shift({1.0, 0.0, 0.0});
        }
        if (k == 50) {
            followed.restart();
        }
        lines = frame(followed, top_view(Kind::ORTHOGRAPHIC, positions[0]));
        if (k == 49) {
            CHECK(lines.empty());
        }
    }
    CHECK(trail_of(lines, 0).empty());
    CHECK(runs(trail_of(lines, 1), {400.f, 290.f}, {400.f, 265.f}, 50));

    // Cleared: no line left, the tracked bodies start anew
    followed.clear();
    CHECK(followed.segments().getVertexCount() == 0);
    place(51);
    followed.restart();
    CHECK(frame(followed, top_view(Kind::ORTHOGRAPHIC, positions[0])).empty()
            && followed.sample_count() == 2);

    // 1.5e11 m out, moving an ulp (2^-15 m) a frame, seen 10 px an ulp from a camera whose
    // positions are taken from its target on the body: after a long follow in the followed frame
    // (samples 3.5e11 m from its origin, of twice the ulp), cleared
    WorldTrails far;
    far.track({0});
    far.shift({-2e11, 0.0, 0.0});
    far.clear();
    const double ulp = std::ldexp(1.0, -15);
    for (int k = 0; k <= 20; k++) {
        positions[0] = {1.5e11 + k * ulp, 0.0, 0.0};
        far.restart();
        Projection projection = top_view(Kind::ORTHOGRAPHIC);
        projection.origin = positions[0];
        projection.scale = projection.reference_scale = 10.0 / ulp;
        lines = frame(far, projection);
    }
    CHECK(runs(trail_of(lines, 0), {200.f, 300.f}, {400.f, 300.f}, 20));
    bool even = true;
    for (size_t k = 0; k < lines.size(); k++) {
        even &= lines[k].to == sf::Vector2f(400.f - 10.f * k, 300.f);
    }
    CHECK(even);
}

void test_white_from_histogram() {
    using namespace Constants::Graphics;
    // The bins centred on a white point: from half their octaves below its octave, whole
    // octaves, so the same for every white point of an octave and an octave on for the next
    const float half_octaves = EXPOSURE_HISTOGRAM_BINS / EXPOSURE_BINS_PER_OCTAVE / 2.f;
    CHECK(ToneMath::histogram_log2_min(1.f) == -half_octaves
            && ToneMath::histogram_log2_min(1.99f) == -half_octaves
            && ToneMath::histogram_log2_min(2.f) == 1.f - half_octaves
            && ToneMath::histogram_log2_min(0.99f) == -1.f - half_octaves
            && ToneMath::histogram_log2_min(std::exp2(-80.3f)) == -81.f - half_octaves
            && ToneMath::histogram_log2_min(AUTO_WHITE_SMALLEST) == -100.f - half_octaves);
    const float log2_min = ToneMath::histogram_log2_min(1.f);
    const auto white = [&](const std::vector<float>& histogram,
                               float quantile = AUTO_WHITE_QUANTILE, float min_white = 0.f) {
        return ToneMath::white_from_histogram(histogram, quantile, min_white, log2_min,
                EXPOSURE_BINS_PER_OCTAVE);
    };
    const auto bin_value = [&](float bin) {  // where a bin, or a point in it, starts
        return std::exp2(log2_min + bin / EXPOSURE_BINS_PER_OCTAVE);
    };
    std::vector<float> histogram(EXPOSURE_HISTOGRAM_BINS, 0.f);
    CHECK(!white(histogram));
    // A single bin: near its top, 0.1% of its blocks above
    histogram[40] = 100.f;
    CHECK_NEAR(*white(histogram), bin_value(41.f - 0.001f), 1e-5);
    // Uniform
    std::fill(histogram.begin(), histogram.end(), 1.f);
    constexpr auto bins = static_cast<float>(EXPOSURE_HISTOGRAM_BINS);
    CHECK_NEAR(*white(histogram) / bin_value(bins - (1.f - AUTO_WHITE_QUANTILE) * bins), 1.0, 1e-5);
    // Right at a bin edge (exactly, in floats): the top of the bin below it
    std::fill(histogram.begin(), histogram.end(), 0.f);
    histogram[10] = 3.f;
    histogram[50] = 1.f;
    CHECK_NEAR(*white(histogram, 0.75f), bin_value(11.f), 1e-6);
    // The floor
    std::fill(histogram.begin(), histogram.end(), 0.f);
    histogram[0] = 5.f;
    CHECK(*white(histogram, AUTO_WHITE_QUANTILE, 1.f) == 1.f);
    CHECK(*white(histogram) < 1.f);
}

// What the white point is measured from: a block's brightest window as one pixel would hold it,
// and how far the discs' own light takes it
void test_white_point_light() {
    using namespace Constants::Graphics;
    // A smooth field counts what its window holds, whatever brighter lies around it; a body
    // alone, all of its light: four times its window's mean
    CHECK(ToneMath::block_light(3.f, 3.f) == 3.f && ToneMath::block_light(3.f, 50.f) == 3.f);
    CHECK(ToneMath::block_light(0.25f, 0.0625f) == 1.f
            && ToneMath::block_light(0.25f, 0.01f) == 1.f
            && ToneMath::block_light(1e-30f, 2.5e-31f) == 4e-30f);
    CHECK(ToneMath::block_light(0.f, 0.f) == 0.f);
    // Between, by the square of how alone it is: a field's straight edge (a row of the 4x4 pixels
    // around it empty: 4/3 of their mean) 3.7% more than its window holds, a row of bodies (twice
    // the mean around) a third more, where in proportion they would count a third and twice more
    CHECK_NEAR(ToneMath::block_light(1.f, 0.75f), 1.0 + 3.0 / 81.0, 1e-6);
    CHECK_NEAR(ToneMath::block_light(1.f, 0.5f), 4.0 / 3.0, 1e-6);
    CHECK_NEAR(ToneMath::block_light(1.f, 0.4f), 1.75, 1e-6);
    // Where discs cover it, at most as much as each covered pixel would hold of it: a window
    // wholly on one what it holds, one with half of it on a small one twice that, and one with a
    // pixel's worth or less, a splat's, all of its light, as a body's
    CHECK(ToneMath::block_light(1.f, 0.25f, 4.f) == 1.f
            && ToneMath::block_light(0.5f, 0.125f, 2.f) == 1.f
            && ToneMath::block_light(0.25f, 0.0625f, 1.f) == 1.f
            && ToneMath::block_light(0.25f, 0.0625f, 0.01f) == 1.f);
    // ...and a limb across a field as bright, what the field's do
    CHECK(ToneMath::block_light(1.f, 1.f, 1.f) == 1.f);

    // The discs' own white point counts from the largest disc's radius: not at all up to the
    // first, wholly from the second, halfway at their geometric mean, never less for a larger
    const double first = DISC_WHITE_RADII_PX.first, second = DISC_WHITE_RADII_PX.second;
    CHECK(ToneMath::disc_white_share(0.0) == 0.f && ToneMath::disc_white_share(0.5 * first) == 0.f
            && ToneMath::disc_white_share(first) == 0.f
            && ToneMath::disc_white_share(second) == 1.f
            && ToneMath::disc_white_share(1e9) == 1.f
            && ToneMath::disc_white_share(std::numeric_limits<double>::infinity()) == 1.f
            && ToneMath::disc_white_share(std::numeric_limits<double>::quiet_NaN()) == 0.f);
    CHECK_NEAR(ToneMath::disc_white_share(std::sqrt(first * second)), 0.5, 1e-6);
    // Smoothly: a quarter of the way in the log, 0.15625 (3 t^2 - 2 t^3)
    CHECK_NEAR(ToneMath::disc_white_share(first * std::pow(second / first, 0.25)), 0.15625, 1e-6);
    bool rising = true;
    for (double r = first; r < second; r *= 1.01) {
        rising &= ToneMath::disc_white_share(1.01 * r) > ToneMath::disc_white_share(r);
    }
    CHECK(rising);
    // The white point that share of the way up to the discs', in log space; never down
    CHECK(ToneMath::white_with_discs(2.f, 32.f, 0.f) == 2.f
            && ToneMath::white_with_discs(2.f, 1.f, 1.f) == 2.f);
    CHECK_NEAR(ToneMath::white_with_discs(2.f, 32.f, 1.f), 32.0, 1e-4);
    CHECK_NEAR(ToneMath::white_with_discs(2.f, 32.f, 0.5f), 8.0, 1e-5);
    CHECK_NEAR(ToneMath::white_with_discs(1e-20f, 1e-8f, 0.25f), 1e-17, 1e-22);
}

void test_quantile_and_smoothing() {
    std::vector<float> values(100);
    std::iota(values.begin(), values.end(), 1.f);
    std::shuffle(values.begin(), values.end(), std::mt19937(7));
    CHECK(ToneMath::quantile(values, 0.95) == 95.f);
    CHECK(ToneMath::quantile(values, 0.0) == 1.f && ToneMath::quantile(values, 1.0) == 100.f);
    std::vector<float> one = {3.f};
    CHECK(ToneMath::quantile(one, 0.95) == 3.f);
    // Halfway in log space after ln 2 time constants, and nearly there after many
    CHECK_NEAR(ToneMath::smoothed(1.0, 4.0, std::log(2.0), 1.0), 2.0, 1e-12);
    CHECK_NEAR(ToneMath::smoothed(1.0, 4.0, 100.0, 1.0), 4.0, 1e-9);
    CHECK_NEAR(ToneMath::smoothed(5.0, 5.0, 0.5, 1.0), 5.0, 1e-12);
}
}  // namespace


// The radii from masses: Chen and Kipping's relation at the Earth's, Jupiter's and the Sun's
// masses (1.008 R_E, 1.255 R_J, 0.960 R_sun), joined at its transitions, rising with the mass but
// for the Jovian worlds; black holes above 300 solar masses at their horizons; nothing massless
void test_body_radius() {
    using namespace BodyRadius;
    constexpr double EARTH = 5.9722e24, JUPITER = 1.89813e27, SUN = SOLAR_MASS_KG;
    CHECK_NEAR(from_mass_m(EARTH) / 6.371e6, 1.008, 1e-3);
    CHECK_NEAR(from_mass_m(JUPITER) / 6.9911e7, 1.2546, 1e-3);
    CHECK_NEAR(from_mass_m(SUN) / 6.957e8, 0.9602, 1e-3);
    for (const double transition : {2.04 * EARTH, 0.414 * JUPITER, 0.08 * SUN}) {
        CHECK_NEAR(from_mass_m(transition * (1.0 + 1e-9)) / from_mass_m(transition), 1.0, 1e-8);
    }
    CHECK(from_mass_m(2.0 * EARTH) > from_mass_m(EARTH)
            && from_mass_m(100.0 * EARTH) > from_mass_m(10.0 * EARTH)
            && from_mass_m(JUPITER) < from_mass_m(0.414 * JUPITER)
            && from_mass_m(10.0 * SUN) > from_mass_m(SUN));
    CHECK(!black_hole(STAR_MASS_MAX_SOLAR * SUN) && black_hole(STAR_MASS_MAX_SOLAR * SUN * 1.01));
    const double hole = 4.3e6 * SUN;
    CHECK_NEAR(from_mass_m(hole),
            2.0 * Constants::Simulation::G * hole
                    / (Constants::Simulation::SPEED_OF_LIGHT * Constants::Simulation::SPEED_OF_LIGHT),
            1.0);
    CHECK(from_mass_m(0.0) == 0.0 && from_mass_m(-1.0) == 0.0);
}

// Sunlit: the Lambert phase function (1 full, 1/pi half, 0 new, against its integral over the
// disc), a body's reflected light (albedo (R / r)^2 Phi summed over the stars; orthographic eyes
// along the view), and the loop's codes against it to within a code, dark on the night side
void test_lighting() {
    using Vec = Projection::Vec;
    constexpr double PI = std::numbers::pi;
    CHECK_NEAR(Lighting::lambert_phase(1.0), 1.0, 1e-15);
    CHECK_NEAR(Lighting::lambert_phase(0.0), 1.0 / PI, 1e-15);
    CHECK_NEAR(Lighting::lambert_phase(-1.0), 0.0, 1e-15);
    // The phase function as the mean of 1.5 max(0, n.l) over the disc a sphere shows
    for (const double alpha : {0.3, 1.2, 2.5}) {
        const Vec l(std::sin(alpha), 0.0, -std::cos(alpha));  // the eye along -z
        double sum = 0.0;
        int count = 0;
        for (double x = -1.0; x <= 1.0; x += 0.002) {
            for (double y = -1.0; y <= 1.0; y += 0.002) {
                if (x * x + y * y < 1.0) {
                    const Vec n(x, y, -std::sqrt(1.0 - x * x - y * y));
                    sum += 1.5 * std::max(n.dot(l), 0.0);
                    count++;
                }
            }
        }
        CHECK_NEAR(sum / count, Lighting::lambert_phase(std::cos(alpha)), 2e-3);
    }
    // From the origin, down +z, a star of 1e9 m 1e11 m from a body: full phase with the star
    // behind the eye, half with it to the side, the two summed; orthographic, the view's axis
    const Projection persp = eye_view(Projection::Kind::PERSPECTIVE);
    const Projection ortho = eye_view(Projection::Kind::ORTHOGRAPHIC);
    const Vec body(0.0, 0.0, 1e12);
    const std::vector<Lighting::Star> behind{
            {.position = body - Vec(0.0, 0.0, 1e11), .radius_m = 1e9}};
    const std::vector<Lighting::Star> side{
            {.position = body + Vec(1e11, 0.0, 0.0), .radius_m = 1e9}};
    CHECK_NEAR(Lighting::reflected(body, behind, 0.5, persp) / (0.5 * 1e-4), 1.0, 1e-9);
    CHECK_NEAR(Lighting::reflected(body, side, 0.5, persp) / (0.5 * 1e-4 / PI), 1.0, 1e-9);
    const std::vector<Lighting::Star> both{behind[0], side[0]};
    CHECK_NEAR(Lighting::reflected(body, both, 0.5, persp) / (0.5 * 1e-4 * (1.0 + 1.0 / PI)), 1.0,
            1e-9);
    CHECK_NEAR(Lighting::reflected(Vec(5e11, 0.0, 1e12), side, 0.5, ortho)
                    / Lighting::reflected(Vec(5e11, 0.0, 1e12), side, 0.5, persp),
            1.0 / (PI * Lighting::lambert_phase(0.4472135955)), 1e-6);
    // The loop's codes, bodies across several chunks round two stars, against reflected(); the
    // night side dark
    std::mt19937 random(5);
    std::uniform_real_distribution<double> u(-2e11, 2e11);
    std::vector<sf::Vector3<double>> positions;
    for (int i = 0; i < 700; i++) {
        positions.emplace_back(u(random), u(random), 1e12 + u(random));
    }
    positions.push_back(body - Vec(0.0, 0.0, 2e11));  // between the eye and the star: new
    const std::vector<Lighting::Star> stars{{.position = body, .radius_m = 7e8},
            {.position = body + Vec(3e11, 1e11, 0.0), .radius_m = 3e8}};
    std::vector<uint8_t> codes(positions.size());
    for (const Projection& projection : {persp, ortho}) {
        Lighting::reflected_codes(positions.data(), static_cast<uint32_t>(positions.size()),
                std::vector<Lighting::Star>{stars[0]}, 0.3, projection, codes.data());
        CHECK(codes.back() == Cue::SIZE_DARK);
        Lighting::reflected_codes(positions.data(), static_cast<uint32_t>(positions.size()), stars,
                0.3, projection, codes.data());
        int worst = 0, off = 0;
        for (size_t i = 0; i + 1 < positions.size(); i++) {
            const double light = Lighting::reflected(positions[i], stars, 0.3, projection);
            const int expected = Cue::size_code(static_cast<float>(std::log2(light)));
            worst = std::max(worst, std::abs(codes[i] - expected));
            off += codes[i] != expected;
        }
        CHECK(worst <= 1 && off < 30);  // a code off where the light is within ~1% of a half step
    }
}

bool is(sf::Glsl::Vec4 texel, float x, float y, float z, float w) {
    return texel.x == x && texel.y == y && texel.z == z && texel.w == w;
}

// The share of a star's disc in view from `point`, counted: lines of sight over the disc against
// the sphere
double counted_share(Vector point, const Lighting::Star& star, Vector centre, double radius_m) {
    const Vector to_star = star.position - point;
    const double distance = to_star.length();
    const Vector axis = to_star / distance;
    const Vector side = axis.cross(std::abs(axis.z) < 0.9 ? Vector(0.0, 0.0, 1.0)
                                                           : Vector(1.0, 0.0, 0.0))
                                .normalized();
    const Vector up = axis.cross(side);
    const double reach = std::tan(std::asin(star.radius_m / distance));
    const Vector to_sphere = centre - point;
    int seen = 0, all = 0;
    constexpr int STEPS = 700;
    for (int i = 0; i < STEPS; i++) {
        for (int j = 0; j < STEPS; j++) {
            const double x = (2.0 * i + 1.0) / STEPS - 1.0, y = (2.0 * j + 1.0) / STEPS - 1.0;
            if (x * x + y * y >= 1.0) {
                continue;
            }
            const Vector ray = (axis + reach * (x * side + y * up)).normalized();
            const double along = ray.dot(to_sphere);
            const double gap_sq = to_sphere.dot(to_sphere) - along * along;
            all++;
            seen += !(along > 0.0 && gap_sq < radius_m * radius_m);
        }
    }
    return static_cast<double>(seen) / all;
}

void test_shadow_shares() {
    constexpr double PI = std::numbers::pi;
    // Two circles' overlap: apart, one in the other, the lens of equal ones a radius apart, and
    // counted on a grid
    CHECK(Shadow::overlap(1.0, 2.0, 3.0) == 0.0);
    CHECK(Shadow::overlap(1.0, 2.0, 3.5) == 0.0);
    CHECK_NEAR(Shadow::overlap(1.0, 2.0, 1.0), PI, 1e-15);
    CHECK_NEAR(Shadow::overlap(2.0, 0.5, 0.3), PI * 0.25, 1e-15);
    CHECK_NEAR(Shadow::overlap(1.0, 1.0, 1.0), 2.0 * PI / 3.0 - std::sqrt(3.0) / 2.0, 1e-12);
    CHECK(Shadow::overlap(0.0, 1.0, 0.5) == 0.0);
    for (const auto& [a, b, d] : {std::array{1.0, 1.5, 1.2}, std::array{1.0, 3.0, 2.5},
                 std::array{2.0, 0.7, 2.2}, std::array{1.0, 8.0, 7.4}, std::array{1.0, 1.0, 0.1},
                 std::array{1.0, 1.0, 1.9}}) {
        int inside = 0;
        constexpr int STEPS = 2000;
        for (int i = 0; i < STEPS; i++) {
            for (int j = 0; j < STEPS; j++) {
                const double x = a * ((2.0 * i + 1.0) / STEPS - 1.0);
                const double y = a * ((2.0 * j + 1.0) / STEPS - 1.0);
                inside += x * x + y * y < a * a && (x - d) * (x - d) + y * y < b * b;
            }
        }
        const double counted = inside * (2.0 * a / STEPS) * (2.0 * a / STEPS);
        CHECK_NEAR(Shadow::overlap(a, b, d), counted, 2e-3 * a * a);
        CHECK_NEAR(Shadow::overlap(b, a, d), Shadow::overlap(a, b, d), 1e-15);
    }
    // A limb far larger than the disc it crosses is a straight edge: the disc's segment beyond
    // it, to the limb's curvature (the radii's ratio), where the lens of the big circle is a
    // millionth to 1e-15 of its area
    for (const double ratio : {1e3, 1e5, 1e7}) {
        for (const double x : {-0.9, -0.3, 0.0, 0.4, 0.95}) {  // the edge from the disc's centre
            const double segment = std::acos(x) - x * std::sqrt(1.0 - x * x);
            CHECK_NEAR(Shadow::overlap(1.0, ratio, ratio + x) / segment, 1.0, 2.0 / ratio);
        }
    }
    // Falling as they part
    double last = Shadow::overlap(1.0, 3.0, 2.0);
    for (double d = 2.01; d < 4.05; d += 0.01) {
        const double area = Shadow::overlap(1.0, 3.0, d);
        CHECK(area <= last);
        last = area;
    }

    // A star's share in view from behind a sphere: a Sun, an Earth 1 AU from it, and points behind
    // the Earth at the Moon's distance and beyond the umbra's end, against counted lines of sight
    const Lighting::Star sun{.position = Vector(3e10, -1e10, 2e10), .radius_m = 6.96e8};
    const Vector axis = Vector(0.6, 0.64, -0.48);
    CHECK_NEAR(axis.length(), 1.0, 1e-15);
    const Vector across = axis.cross(Vector(0.0, 0.0, 1.0)).normalized();
    const double au = 1.496e11, earth_radius = 6.371e6;
    const Vector earth = sun.position + au * axis;
    const Shadow::Cone shadow = Shadow::cone(sun, earth, earth_radius);
    CHECK(shadow.casts());
    CHECK_NEAR((shadow.axis - axis).length(), 0.0, 1e-15);
    CHECK_NEAR(shadow.distance_m / au, 1.0, 1e-15);
    // The umbra ends R_o D / (R_s - R_o) behind the Earth, and the cones' radii at the Moon's
    // distance are the ones of similar triangles, to the cones' angles' squares
    const double umbra_end = earth_radius * au / (sun.radius_m - earth_radius);
    CHECK_NEAR(shadow.umbra / shadow.umbra_slope / umbra_end, 1.0, 1e-4);
    const double moon_way = 3.844e8;
    CHECK_NEAR((shadow.umbra - moon_way * shadow.umbra_slope)
                       / (earth_radius - moon_way * (sun.radius_m - earth_radius) / au),
            1.0, 1e-4);
    CHECK_NEAR((shadow.penumbra + moon_way * shadow.penumbra_slope)
                       / (earth_radius + moon_way * (sun.radius_m + earth_radius) / au),
            1.0, 1e-4);
    const auto share_at = [&](double depth, double off) {
        return shadow.visible(earth + depth * axis + off * across);
    };
    CHECK(share_at(moon_way, 0.0) == 0.0);       // a total lunar eclipse
    CHECK(share_at(moon_way, 4.5e6) == 0.0);     // the umbra there is 4.6e6 m wide
    CHECK(share_at(moon_way, 8.3e6) == 1.0);     // and the penumbra 8.2e6
    CHECK(share_at(-moon_way, 0.0) == 1.0);      // between the Sun and the Earth
    CHECK(share_at(1e5, 7e6) == 1.0);            // beside the Earth
    for (const double off : {4.7e6, 5.5e6, 6.4e6, 7.3e6, 8.1e6}) {
        const double share = share_at(moon_way, off);
        CHECK(share > 0.0 && share < 1.0);
        CHECK_NEAR(share, counted_share(earth + moon_way * axis + off * across, sun, earth,
                                  earth_radius),
                3e-3);
    }
    // Beyond the umbra the Earth is a dot on the Sun: its disc's share of the Sun's, on the axis
    // exactly and off it counted
    const double far = 3.0 * umbra_end;
    const double ratio = (earth_radius / far) / (sun.radius_m / (au + far));
    CHECK_NEAR(share_at(far, 0.0), 1.0 - ratio * ratio, 1e-6);
    for (const double off : {0.0, 9e6, 1.5e7, 2.2e7}) {
        CHECK_NEAR(share_at(far, off),
                counted_share(earth + far * axis + off * across, sun, earth, earth_radius), 3e-3);
    }
    // Just above the Earth's surface: behind it, and where the Sun is on the horizon, which dips
    // by the height: its centre on it, its limbs, and beyond them; inside the Earth
    CHECK(share_at(earth_radius + 1.0, 0.0) == 0.0);
    const double sun_angle = std::asin(sun.radius_m / au);
    const auto on_horizon = [&](double height, double elevation) {  // the Sun's centre's, radii
        const double dip = std::acos(earth_radius / (earth_radius + height));
        const double past = dip - elevation * sun_angle;  // the terminator
        return earth + (earth_radius + height) * (std::sin(past) * axis + std::cos(past) * across);
    };
    // (to the Sun's parallax across the Earth's radius, a hundredth of its own)
    CHECK_NEAR(shadow.visible(on_horizon(1.0, 0.0)), 0.5, 7e-3);
    CHECK(shadow.visible(on_horizon(1.0, 1.02)) == 1.0);
    CHECK(shadow.visible(on_horizon(1.0, -1.02)) == 0.0);
    CHECK(shadow.visible(on_horizon(1e4, 5.0)) == 1.0);
    for (const double height : {1.0, 1e3, 3e5}) {
        for (const double elevation : {-0.9, -0.5, 0.3, 0.8}) {
            const Vector point = on_horizon(height, elevation);
            const double share = shadow.visible(point);
            CHECK(share > 0.0 && share < 1.0);
            CHECK_NEAR(share, counted_share(point, sun, earth, earth_radius), 3e-3);
            // As a straight horizon across the Sun's disc cuts it
            const double segment =
                    std::acos(elevation) - elevation * std::sqrt(1.0 - elevation * elevation);
            CHECK_NEAR(share, 1.0 - segment / PI, 7e-3);
        }
    }
    CHECK(Shadow::visible(0.5 * earth_radius * across, axis, au, sun.radius_m, earth_radius)
            == 0.0);
    // Beyond the Sun, which is then the nearer: the Earth behind it hides nothing
    CHECK(Shadow::visible(-(au + 1e11) * axis, axis, au, sun.radius_m, earth_radius) == 1.0);
    CHECK(Shadow::visible(-(au + 1e11) * axis + 1e6 * across, axis, au, sun.radius_m,
                  earth_radius)
            == 1.0);
    // The cones' test and the exact share agree wherever a point is
    std::mt19937 random(11);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    for (int i = 0; i < 200'000; i++) {
        // Half of them near the Earth, where the cones touch it
        const bool near = i % 2 == 0;
        const double depth = near ? 2e5 * (unit(random) - 0.5) : -1e9 + 6e9 * unit(random);
        const double off = near ? earth_radius + 1e3 * unit(random) : 4e7 * unit(random);
        const Vector point = earth + depth * axis + off * across;
        if ((point - earth).length() <= earth_radius) {
            continue;
        }
        const double exact = Shadow::visible(point - earth, axis, au, sun.radius_m, earth_radius);
        CHECK_NEAR(shadow.visible(point), exact, 1e-9);
    }
    // A sphere larger than its star: the umbra widens behind it
    const Lighting::Star dwarf{.position = Vector(), .radius_m = 1e7};
    const Shadow::Cone wide = Shadow::cone(dwarf, Vector(1e10, 0.0, 0.0), 7e7);
    CHECK(wide.umbra_slope < 0.0);
    CHECK(wide.visible(Vector(1e10 + 5e10, 3.5e8, 0.0)) == 0.0);  // 3.7e8 m wide there
    CHECK(wide.visible(Vector(1e10 + 5e10, 5e8, 0.0)) == 1.0);    // the penumbra 4.7e8
    CHECK_NEAR(wide.visible(Vector(1e10 + 5e10, 4.2e8, 0.0)),
            counted_share(Vector(1e10 + 5e10, 4.2e8, 0.0), dwarf, Vector(1e10, 0.0, 0.0), 7e7),
            3e-3);
    // No shadow of the star itself, of a sphere that touches it, of one without a size, or of
    // what isn't a number
    CHECK(!Shadow::cone(sun, sun.position, sun.radius_m).casts());
    CHECK(!Shadow::cone(sun, sun.position + Vector(6.9e8, 0.0, 0.0), 1e7).casts());
    CHECK(!Shadow::cone(sun, earth, 0.0).casts());
    CHECK(!Shadow::cone(sun, Vector(std::nan(""), 0.0, 0.0), 1e6).casts());
    CHECK(Shadow::cone(sun, sun.position, sun.radius_m).visible(earth) == 1.0);
    CHECK(shadow.visible(Vector(std::nan(""), 0.0, 0.0)) == 1.0);

    // A ring's particles as a slab's: a thin ring's give all of their light; from the lit side,
    // the particles' summed light, covered / mu of it a pixel, is the slab's single scattering
    // mu0 / (mu0 + mu) (1 - e^-x); through it, at equal angles, e^(-tau / mu) of a thin one's
    CHECK(Shadow::slab_share(0.0, 0.5, 0.5, true) == 1.0);
    CHECK_NEAR(Shadow::slab_share(1e-9, 0.3, 0.7, true), 1.0, 1e-8);
    CHECK_NEAR(Shadow::slab_share(1e-9, 0.3, 0.7, false), 1.0, 1e-8);
    for (const double covered : {0.05, 0.4, 0.8, 0.97}) {
        const double tau = -std::log(1.0 - covered);
        for (const auto& [mu0, mu] : {std::pair(0.33, 0.5), std::pair(0.9, 0.1),
                     std::pair(0.02, 0.6), std::pair(0.5, 0.5)}) {
            const double x = tau * (1.0 / mu0 + 1.0 / mu);
            CHECK_NEAR(covered / mu * Shadow::slab_share(covered, mu0, mu, true),
                    mu0 / (mu0 + mu) * (1.0 - std::exp(-x)), 1e-12);
            CHECK_NEAR(Shadow::slab_share(covered, mu0, mu, true),
                    Shadow::slab_share(covered, mu, mu0, true), 1e-12);
            const double through = Shadow::slab_share(covered, mu0, mu, false);
            CHECK_NEAR(through, Shadow::slab_share(covered, mu, mu0, false), 1e-12);
            if (mu0 != mu) {
                CHECK_NEAR(through, tau / covered * (std::exp(-tau / mu) - std::exp(-tau / mu0))
                                            / (tau / mu0 - tau / mu),
                        1e-12);
            }
            else {
                CHECK_NEAR(through, tau / covered * std::exp(-tau / mu), 1e-12);
                CHECK_NEAR(Shadow::slab_share(covered, mu0 * (1.0 + 1e-9), mu, false), through,
                        1e-8);
            }
            CHECK(through < Shadow::slab_share(covered, mu0, mu, true));
        }
    }
    // What is covered beyond RING_COVERED_MAX counts as that
    CHECK(Shadow::slab_share(1.0, 0.5, 0.5, true) > 0.0);
    CHECK(std::isfinite(Shadow::slab_share(2.0, 0.5, 0.5, false)));

    // A ring's covered share between its bins' centres, and what passes it: (1 - covered)^(1/mu)
    // where a line crosses its plane within its span and reach
    Shadow::Ring ring{.host = 0, .group = 1, .normal = Vector(0.0, 0.0, 1.0), .inner_m = 1.0,
            .outer_m = 2.0};
    for (uint32_t b = 0; b < Shadow::RING_BINS; b++) {
        ring.covered[b] = b < Shadow::RING_BINS / 2 ? 0.5f : 0.2f;
    }
    // Bins of equal areas: by the radius squared, from 1 to 4 here
    const double bin = 3.0 / Shadow::RING_BINS;
    CHECK_NEAR(ring.bins_per_m2(), Shadow::RING_BINS / 3.0, 1e-12);
    CHECK_NEAR(ring.covered_at(std::sqrt(1.0 + 10.5 * bin)), 0.5, 1e-12);
    CHECK_NEAR(ring.covered_at(std::sqrt(1.0 + 200.5 * bin)), 0.2, 1e-7);
    CHECK_NEAR(ring.covered_at(std::sqrt(2.5)), 0.35, 1e-7);  // between the two halves
    CHECK_NEAR(ring.covered_at(1.0), 0.25, 1e-12);            // its edge: half the first bin's
    CHECK_NEAR(ring.covered_at(2.0), 0.1, 1e-7);
    CHECK(ring.covered_at(std::sqrt(1.0 - 0.6 * bin)) == 0.0);
    CHECK(ring.covered_at(std::sqrt(4.0 + 0.6 * bin)) == 0.0);
    CHECK(ring.covered_at(std::nan("")) == 0.0);
    constexpr double FAR = 1e30;
    CHECK_NEAR(ring.passes(Vector(1.2, 0.0, -1.0), Vector(0.0, 0.0, 1.0), FAR), 0.5, 1e-12);
    CHECK_NEAR(ring.passes(Vector(1.2, 0.0, 1.0), Vector(0.0, 0.0, -1.0), FAR), 0.5, 1e-12);
    CHECK_NEAR(ring.passes(Vector(1.2, 0.0, -0.2), Vector(0.0, std::sqrt(0.75), 0.5), FAR), 0.25,
            1e-12);  // at half the cosine, through twice as much
    CHECK_NEAR(ring.passes(Vector(1.8, 0.0, -1.0), Vector(0.0, 0.0, 1.0), FAR), 0.8, 1e-7);
    CHECK(ring.passes(Vector(1.2, 0.0, -1.0), Vector(0.0, 0.0, -1.0), FAR) == 1.0);  // away
    CHECK(ring.passes(Vector(1.2, 0.0, -1.0), Vector(1.0, 0.0, 0.0), FAR) == 1.0);   // along it
    CHECK(ring.passes(Vector(1.2, 0.0, -1.0), Vector(0.0, 0.0, 1.0), 0.9) == 1.0);   // short of it
    CHECK(ring.passes(Vector(0.5, 0.0, -1.0), Vector(0.0, 0.0, 1.0), FAR) == 1.0);   // inside it
    CHECK(ring.passes(Vector(2.5, 0.0, -1.0), Vector(0.0, 0.0, 1.0), FAR) == 1.0);   // outside
    // Nearly along the plane: as at RING_MU_MIN
    CHECK_NEAR(ring.passes(Vector(1.2, 0.0, -1e-9), Vector(0.0, std::sqrt(1.0 - 1e-12), 1e-6), FAR),
            std::pow(0.5, 1.0 / Constants::Graphics::RING_MU_MIN), 1e-12);
}

// A star, a planet with a moon and a ring of particles in a tilted plane (an inner part covered by
// 0.6, an outer one by 0.1), and a belt round the star. The bodies in the order star, planet,
// moon, ring, belt, so that chunks of the lighting pass hold one host's bodies, several hosts'
// and none's.
struct ShadowSystem {
    static constexpr uint32_t RING = 40'000, BELT = 900;
    static constexpr double INNER = 8e7, MIDDLE = 1e8, OUTER = 1.3e8;
    static constexpr double DENSE = 0.6, SPARSE = 0.1;
    std::vector<Vector> positions;
    std::vector<double> masses;
    std::vector<uint8_t> groups;        // 0 the star and the moon, 1 the ring, 2 the belt, 3 the planet
    std::vector<double> cross_sections;
    std::vector<Shadow::Caster> casters;
    Lighting::Star star{.position = Vector(), .radius_m = 7e8};
    Vector planet = Vector(1.4e12, 2e11, -1e11);
    double planet_radius = 6e7, moon_radius = 2.5e6;
    Vector normal = Vector(0.3, -0.2, 0.93).normalized();

    explicit ShadowSystem(Vector moon_from_planet = Vector(0.0, 1.2e9, 0.0)) {
        std::mt19937 random(3);
        std::uniform_real_distribution<double> unit(0.0, 1.0);
        positions = {star.position, planet, planet + moon_from_planet};
        masses = {2e30, 6e26, 1e23};
        groups = {0, 3, 0};
        const double dense_area = DENSE * (MIDDLE * MIDDLE - INNER * INNER);
        const double sparse_area = SPARSE * (OUTER * OUTER - MIDDLE * MIDDLE);
        const Vector u = normal.cross(Vector(0.0, 0.0, 1.0)).normalized(), v = normal.cross(u);
        for (uint32_t i = 0; i < RING; i++) {
            const bool dense = unit(random) < dense_area / (dense_area + sparse_area);
            const double lo = dense ? INNER : MIDDLE, hi = dense ? MIDDLE : OUTER;
            const double r = std::sqrt(lo * lo + (hi * hi - lo * lo) * unit(random));
            const double angle = 2.0 * std::numbers::pi * unit(random);
            positions.push_back(planet + r * (std::cos(angle) * u + std::sin(angle) * v));
            masses.push_back(0.0);
            groups.push_back(1);
        }
        for (uint32_t i = 0; i < BELT; i++) {
            const double angle = 2.0 * std::numbers::pi * unit(random);
            positions.emplace_back(4e11 * std::cos(angle), 4e11 * std::sin(angle),
                    1e10 * (unit(random) - 0.5));
            masses.push_back(0.0);
            groups.push_back(2);
        }
        const double particle =
                std::numbers::pi * (dense_area + sparse_area) / RING;  // what each covers
        cross_sections = {0.0, particle, particle, 0.0};
        casters = {{.index = 0, .radius_m = star.radius_m, .mass = masses[0], .star = true},
                {.index = 1, .radius_m = planet_radius, .mass = masses[1], .star = false},
                {.index = 2, .radius_m = moon_radius, .mass = masses[2], .star = false}};
    }

    Shadow::Scene scene() const {
        return Shadow::Scene(casters, groups, cross_sections);
    }
    auto count() const {
        return static_cast<uint32_t>(positions.size());
    }
};

void test_shadow_scene() {
    using Constants::Graphics::SHADOW_REFRESH_BODIES;
    const ShadowSystem system;
    const uint32_t n = system.count();
    Shadow::Scene scene = system.scene();
    scene.measure(system.positions.data(), system.masses.data());
    // Hosts: the planet's moon and ring particles its own; the planet, the star and the belt
    // nobody's (the star pulls on them hardest)
    const std::vector<uint16_t>& hosts = scene.hosts();
    CHECK(hosts.size() == n);
    CHECK(hosts[0] == Shadow::NO_HOST && hosts[1] == Shadow::NO_HOST && hosts[2] == 1);
    CHECK(std::all_of(hosts.begin() + 3, hosts.begin() + 3 + ShadowSystem::RING,
            [](uint16_t host) { return host == 1; }));
    CHECK(std::all_of(hosts.begin() + 3 + ShadowSystem::RING, hosts.end(),
            [](uint16_t host) { return host == Shadow::NO_HOST; }));
    {
        // A planet's host isn't its moon, whose tides pull on it harder than its star's (the
        // Moon's on the Earth): a host is at least as heavy. Twins host each other; a body
        // without a mass hosts nothing; candidates alone are looked at.
        const std::vector<Vector> positions{Vector(), Vector(1.5e11, 0.0, 0.0),
                Vector(1.5e11 + 3.8e8, 0.0, 0.0), Vector(1.5e11, 4e8, 0.0),
                Vector(1.5e11, 4.1e8, 0.0), Vector(1.5e11, -1e7, 0.0),
                Vector(1.5e11, 3e8, 0.0)};
        const std::vector<double> masses{2e30, 6e24, 7.3e22, 7.3e22, 0.0, 0.0, 0.0};
        std::vector<Shadow::Caster> casters;
        for (uint32_t i = 0; i < 5; i++) {
            casters.push_back({.index = i, .radius_m = 1e6, .mass = masses[i], .star = i == 0});
        }
        std::vector<uint16_t> found(7, 7);
        const std::vector<uint16_t> all{0, 1, 2, 3, 4};
        Shadow::assign_hosts(positions.data(), masses.data(), casters, all, 0, 7, found.data());
        CHECK(found[0] == Shadow::NO_HOST && found[1] == Shadow::NO_HOST);
        CHECK(found[2] == 1 && found[3] == 1);
        CHECK(found[4] == 3);  // the massless one: the moon 1e7 m from it
        CHECK(found[5] == 1);
        CHECK(found[6] == 1);  // the planet's pull, though a moon is three times nearer
        const std::vector<Vector> twins{Vector(), Vector(1e11, 0.0, 0.0), Vector(1e11, 1e8, 0.0)};
        const std::vector<double> twin_masses{2e30, 5e24, 5e24};
        std::vector<Shadow::Caster> twin_casters;
        for (uint32_t i = 0; i < 3; i++) {
            twin_casters.push_back(
                    {.index = i, .radius_m = 1e6, .mass = twin_masses[i], .star = i == 0});
        }
        const std::vector<uint16_t> three{0, 1, 2};
        Shadow::assign_hosts(twins.data(), twin_masses.data(), twin_casters, three, 1, 3,
                found.data());
        CHECK(found[1] == 2 && found[2] == 1 && found[0] == Shadow::NO_HOST);
        const std::vector<uint16_t> star_only{0};
        Shadow::assign_hosts(positions.data(), masses.data(), casters, star_only, 0, 7,
                found.data());
        CHECK(std::all_of(found.begin(), found.end(),
                [](uint16_t host) { return host == Shadow::NO_HOST; }));
    }

    // The ring, measured: its plane, its span, and what its particles cover
    CHECK(scene.rings().size() == 1);
    const Shadow::Ring ring = scene.rings().at(0);
    CHECK(ring.host == 1 && ring.group == 1);
    CHECK_NEAR(std::abs(ring.normal.dot(system.normal)), 1.0, 1e-9);
    CHECK_NEAR(ring.normal.length(), 1.0, 1e-12);
    CHECK_NEAR(ring.inner_m / ShadowSystem::INNER, 1.0, 1e-3);
    CHECK_NEAR(ring.outer_m / ShadowSystem::OUTER, 1.0, 1e-3);
    const double inner_sq = ring.inner_m * ring.inner_m;
    const double width_sq = 1.0 / ring.bins_per_m2();  // a bin's, of the radius squared
    double dense = 0.0, sparse = 0.0;
    int dense_bins = 0, sparse_bins = 0;
    for (uint32_t b = 0; b < Shadow::RING_BINS; b++) {
        const double lo = std::sqrt(inner_sq + b * width_sq);
        const double hi = std::sqrt(inner_sq + (b + 1) * width_sq);
        if (hi < ShadowSystem::MIDDLE) {
            dense += ring.covered[b];
            dense_bins++;
            CHECK_NEAR(ring.covered[b], ShadowSystem::DENSE, 0.3 * ShadowSystem::DENSE);
        }
        else if (lo > ShadowSystem::MIDDLE) {
            sparse += ring.covered[b];
            sparse_bins++;
            CHECK_NEAR(ring.covered[b], ShadowSystem::SPARSE, 0.5 * ShadowSystem::SPARSE);
        }
    }
    CHECK(dense_bins > 80 && sparse_bins > 160);
    CHECK_NEAR(dense / dense_bins, ShadowSystem::DENSE, 0.02 * ShadowSystem::DENSE);
    CHECK_NEAR(sparse / sparse_bins, ShadowSystem::SPARSE, 0.03 * ShadowSystem::SPARSE);
    const std::vector<float> texels = scene.ring_texels();
    CHECK(texels.size() == 4 * Shadow::RING_BINS);
    for (uint32_t b = 0; b < Shadow::RING_BINS; b++) {
        CHECK(texels[4 * b] == ring.covered[b] && texels[4 * b + 1] == 0.f);
    }
    {
        // The same from rounds of refresh(), SHADOW_REFRESH_BODIES bodies a call: a round for the
        // hosts and the ring's plane, one for its counts; and again, the planet and its own having
        // moved
        Shadow::Scene rolling = system.scene();
        const uint32_t calls = (n + SHADOW_REFRESH_BODIES - 1) / SHADOW_REFRESH_BODIES;
        for (uint32_t call = 0; call < 2 * calls; call++) {
            CHECK(rolling.rings().empty());
            CHECK(rolling.refresh(system.positions.data(), system.masses.data())
                    == (call + 1 == 2 * calls));
        }
        CHECK(rolling.hosts() == hosts);
        CHECK(rolling.rings().size() == 1);
        CHECK(rolling.rings().at(0).covered == ring.covered);
        CHECK(rolling.rings().at(0).normal == ring.normal);
        std::vector<Vector> moved = system.positions;
        for (uint32_t i = 1; i < 3 + ShadowSystem::RING; i++) {
            moved[i] += Vector(3e9, -2e9, 5e8);
        }
        for (uint32_t call = 0; call < calls; call++) {
            CHECK(rolling.refresh(moved.data(), system.masses.data()) == (call + 1 == calls));
        }
        CHECK(rolling.hosts() == hosts);
        CHECK_NEAR(std::abs(rolling.rings().at(0).normal.dot(system.normal)), 1.0, 1e-9);
        double difference = 0.0;
        for (uint32_t b = 0; b < Shadow::RING_BINS; b++) {
            difference += std::abs(rolling.rings().at(0).covered[b] - ring.covered[b]);
        }
        CHECK(difference / Shadow::RING_BINS < 1e-3);  // a particle at a bin's edge, rounded
        // Without the ring's particles the ring goes, a round later
        std::vector<Vector> scattered = moved;
        for (uint32_t i = 3; i < 3 + ShadowSystem::RING; i++) {
            scattered[i] = Vector(4e11, 1e9 * i, 0.0);
        }
        for (uint32_t call = 0; call < calls; call++) {
            rolling.refresh(scattered.data(), system.masses.data());
        }
        CHECK(rolling.rings().empty());
        CHECK(rolling.ring_texels().size() == 4 * Shadow::RING_BINS);
    }
    {
        // Too few particles are no ring, nor are particles that cover next to nothing, nor ones
        // without a cross-section; a host's largest group of particles is its ring
        ShadowSystem few;
        std::fill(few.groups.begin() + 3 + 200, few.groups.begin() + 3 + ShadowSystem::RING, 0);
        Shadow::Scene none = few.scene();
        none.measure(few.positions.data(), few.masses.data());
        CHECK(none.rings().empty());
        ShadowSystem dust;
        dust.cross_sections[1] *= 1e-3;
        Shadow::Scene thin = dust.scene();
        thin.measure(dust.positions.data(), dust.masses.data());
        CHECK(thin.rings().empty());
        ShadowSystem two;
        std::fill(two.groups.begin() + 3, two.groups.begin() + 3 + 10'000, 2);
        Shadow::Scene larger = two.scene();
        larger.measure(two.positions.data(), two.masses.data());
        CHECK(larger.rings().size() == 1 && larger.rings().at(0).group == 1);
        // Particles of a group without a cross-section are no ring's, however many
        ShadowSystem unstyled;
        std::fill(unstyled.groups.begin() + 3, unstyled.groups.begin() + 3 + 25'000, 3);
        Shadow::Scene beside = unstyled.scene();
        beside.measure(unstyled.positions.data(), unstyled.masses.data());
        CHECK(beside.rings().size() == 1 && beside.rings().at(0).group == 1);
    }

    // A frame's shadows: chunk by chunk as body by body, the bodies behind the planet dark, and a
    // ring particle's light its slab's share: seen from far or in orthographic, at the cosine the
    // ring is seen at from its planet; from near, at its own (both between the table's levels)
    const std::vector<Lighting::Star> stars{system.star};
    const std::vector<uint8_t> all_visible(4, 1);
    const Shadow::Cone shadow = Shadow::cone(system.star, system.planet, system.planet_radius);
    const Vector to_star = system.star.position - system.planet;
    const double mu0 = std::abs(ring.normal.dot(to_star)) / to_star.length();
    const Projection projection = eye_view(Projection::Kind::PERSPECTIVE);
    const Projection beside = Camera({.kind = Projection::Kind::PERSPECTIVE,
                                             .target = system.planet, .distance_m = 6e8,
                                             .yaw_rad = 2.1, .pitch_rad = 0.25, .fov_rad = 0.8},
            {1600.0, 900.0}).projection();
    const Projection above = Camera({.kind = Projection::Kind::PERSPECTIVE,
                                            .target = system.planet, .distance_m = 6e8,
                                            .yaw_rad = 2.1, .pitch_rad = 1.0, .fov_rad = 0.8},
            {1600.0, 900.0}).projection();  // the side the star doesn't light
    int unlit_sides = 0;
    for (const auto& [view, from_near] : {std::pair(projection, false), std::pair(beside, true),
                 std::pair(above, true),
                 std::pair(eye_view(Projection::Kind::ORTHOGRAPHIC), false)}) {
        const Shadow::Frame its = scene.frame(system.positions.data(), stars, view, all_visible);
        CHECK(its.star_count() == 1);
        const bool orthographic = view.kind == Projection::Kind::ORTHOGRAPHIC;
        const Vector eye = view.origin + view.eye;
        const Vector ring_to_eye = orthographic ? -view.forward : eye - system.planet;
        const bool near = !orthographic
                          && ring_to_eye.length()
                                     < Constants::Graphics::RING_NEAR_RADII * ring.outer_m;
        const bool lit_side = ring.normal.dot(ring_to_eye) * ring.normal.dot(to_star) > 0.0;
        unlit_sides += !lit_side;
        uint32_t dark = 0, partly = 0, chunks_reached = 0, lifted = 0, lifted_alike = 0;
        double mu_least = 1.0, mu_most = 0.0;
        for (uint32_t first = 0; first < n; first += Lighting::CHUNK) {
            const uint32_t count = std::min(Lighting::CHUNK, n - first);
            double out[Lighting::CHUNK];
            const bool reached = its.shares(first, count, 0, &system.positions[first], out);
            chunks_reached += reached;
            for (uint32_t i = 0; i < count; i++) {
                const uint32_t body = first + i;
                const Vector position = system.positions[body];
                const double share = its.share(body, 0, position);
                if (reached) {
                    CHECK_NEAR(out[i], share, 1e-12);
                }
                else {
                    CHECK(share == 1.0);
                }
                const double seen = hosts[body] == 1 ? shadow.visible(position) : 1.0;
                CHECK_NEAR(its.visible(body, 0, position), seen, 1e-15);
                if (system.groups[body] == 1) {
                    const Vector q = position - system.planet;
                    const double height = q.dot(ring.normal);
                    const auto bin = std::clamp<int>(
                            static_cast<int>((q.dot(q) - height * height - inner_sq) / width_sq),
                            0, Shadow::RING_BINS - 1);
                    const Vector to_eye = near ? eye - position : ring_to_eye;
                    const double mu = std::abs(to_eye.dot(ring.normal)) / to_eye.length();
                    mu_least = std::min(mu_least, mu);
                    mu_most = std::max(mu_most, mu);
                    const double expected =
                            seen * Shadow::slab_share(ring.covered[bin], mu0, mu, lit_side);
                    // Linear between levels 1/32 apart: within 1.2% here, as far as 4 degrees
                    // from the ring's plane (a particle's light is coded in half octaves)
                    CHECK_NEAR(share, expected, 0.02 * expected + 1e-12);
                    dark += seen == 0.0;
                    partly += seen > 0.0 && seen < 1.0;
                    // Off the ring's plane, the bin of its radius in the plane still (a particle
                    // at a bin's edge may round into the next)
                    const Vector off_plane = position + 2e7 * ring.normal;
                    if (!near && seen == 1.0 && shadow.visible(off_plane) == 1.0) {
                        lifted++;
                        lifted_alike += its.share(body, 0, off_plane) == share;
                    }
                }
                else {
                    CHECK(share == seen);
                }
            }
        }
        // The planet's shadow crosses the ring: a share of its particles dark, a few in the
        // penumbra; the belt's chunks aren't reached. From near, the particles are seen at
        // cosines apart (0.07 to 0.11 and 0.52 to 0.73 here); from far, all at the ring's.
        CHECK(dark > ShadowSystem::RING / 20 && dark < ShadowSystem::RING / 2 && partly > 0);
        CHECK(chunks_reached == (3 + ShadowSystem::RING + Lighting::CHUNK - 1) / Lighting::CHUNK);
        CHECK(near ? mu_most - mu_least > 0.03 : mu_most - mu_least < 1e-12);
        CHECK(near == from_near);
        CHECK(near || (lifted > ShadowSystem::RING / 2 && lifted_alike > 0.99 * lifted));
    }
    CHECK(unlit_sides == 1);
    {
        // Bodies just above their host's surface round its terminator, where the cones touch the
        // sphere: a chunk of them as body by body, some in the dark, some in full light, some
        // seeing a part of the star
        std::mt19937 random(21);
        std::uniform_real_distribution<double> unit(0.0, 1.0);
        std::vector<Vector> positions{system.star.position, system.planet};
        const Vector axis = shadow.axis;
        const Vector side = axis.cross(Vector(0.0, 0.0, 1.0)).normalized();
        const double star_angle = system.star.radius_m / shadow.distance_m;
        while (positions.size() < 2 + 3 * Lighting::CHUNK) {
            const double height = 1.0 + 1e4 * unit(random);
            const double past = 3.0 * star_angle * (2.0 * unit(random) - 1.0)
                                + std::acos(system.planet_radius / (system.planet_radius + height));
            positions.push_back(system.planet + (system.planet_radius + height)
                                                        * (std::sin(past) * axis
                                                                + std::cos(past) * side));
        }
        // And in the slivers between the sphere and where its cones touch it, a metre above the
        // surface (the star's angular radius squared times the planet's radius is 15 m): past
        // the terminator, before the umbra's cone touches the sphere, the star still shows above
        // the horizon; before it, short of the penumbra's, it is already partly below
        const double r = system.planet_radius;
        const double umbra_sin = shadow.umbra_from / r, penumbra_sin = -shadow.penumbra_from / r;
        for (int k = 0; k < 3; k++) {
            const double f = 0.1 * (k + 1);
            positions[Lighting::CHUNK + 2 * k] =
                    system.planet + f * shadow.umbra_from * axis
                    + r * (1.0 + 0.05 * umbra_sin * umbra_sin) * side;
            positions[Lighting::CHUNK + 2 * k + 1] =
                    system.planet + f * shadow.penumbra_from * axis
                    + r * (1.0 + 0.05 * penumbra_sin * penumbra_sin) * side;
        }
        std::vector<double> masses(positions.size(), 0.0);
        masses[0] = system.masses[0];
        masses[1] = system.masses[1];
        const std::vector<uint8_t> one_group(positions.size(), 0);
        Shadow::Scene low({system.casters[0], system.casters[1]}, one_group, {0.0});
        low.measure(positions.data(), masses.data());
        const Shadow::Frame its = low.frame(positions.data(), stars, projection, {{1}});
        double out[Lighting::CHUNK];
        CHECK(its.shares(Lighting::CHUNK, Lighting::CHUNK, 0, &positions[Lighting::CHUNK], out));
        int in_dark = 0, in_light = 0, between = 0;
        for (uint32_t i = 0; i < Lighting::CHUNK; i++) {
            const Vector position = positions[Lighting::CHUNK + i];
            CHECK(low.hosts()[Lighting::CHUNK + i] == 1);
            CHECK(out[i] == shadow.visible(position));
            in_dark += out[i] == 0.0;
            in_light += out[i] == 1.0;
            between += out[i] > 0.0 && out[i] < 1.0;
        }
        CHECK(in_dark > 30 && in_light > 30 && between > 30);
        for (uint32_t k = 0; k < 6; k++) {
            CHECK(out[k] > 0.05 && out[k] < 0.999);
        }
    }
    const Shadow::Frame frame =
            scene.frame(system.positions.data(), stars, projection, all_visible);
    CHECK(frame.visible(2, 0, system.positions[2]) == 1.0);  // the moon, beside the planet
    CHECK(frame.visible(2, 0, system.planet + 5e8 * shadow.axis) == 0.0);  // behind it
    for (const Projection::Kind kind : {Projection::Kind::PERSPECTIVE,
                 Projection::Kind::ORTHOGRAPHIC}) {
        const Projection view = eye_view(kind);
        const Shadow::Frame its = scene.frame(system.positions.data(), stars, view, all_visible);
        std::vector<uint8_t> codes(n), plain(n);
        Lighting::reflected_codes(system.positions.data(), n, stars, 0.3, view, codes.data(),
                &its);
        Lighting::reflected_codes(system.positions.data(), n, stars, 0.3, view, plain.data());
        int worst = 0, off = 0, darkened = 0;
        for (uint32_t i = 0; i < n; i++) {
            const double visible[] = {its.share(i, 0, system.positions[i])};
            const double light =
                    Lighting::reflected(system.positions[i], stars, 0.3, view, visible);
            const int expected = light > 0.0
                                         ? Cue::size_code(static_cast<float>(std::log2(light)))
                                         : Cue::SIZE_DARK;
            if (plain[i] != Cue::SIZE_DARK && expected != Cue::SIZE_DARK) {
                worst = std::max(worst, std::abs(codes[i] - expected));
                off += codes[i] != expected;
            }
            else {
                CHECK(codes[i] == expected || plain[i] == Cue::SIZE_DARK);
            }
            darkened += codes[i] == Cue::SIZE_DARK && plain[i] != Cue::SIZE_DARK;
            if (system.groups[i] != 1 && i != 2) {
                CHECK(codes[i] == plain[i]);  // the belt, the star and the planet as without
            }
        }
        CHECK(worst <= 1 && off < static_cast<int>(n) / 20);
        CHECK(darkened > static_cast<int>(ShadowSystem::RING) / 20);
    }
    {
        // A hidden planet casts no shadow; hidden ring particles are no slab
        std::vector<uint8_t> no_planet = all_visible, no_ring = all_visible;
        no_planet[3] = 0;
        no_ring[1] = 0;
        const Shadow::Frame unshadowed =
                scene.frame(system.positions.data(), stars, projection, no_planet);
        const Shadow::Frame bare = scene.frame(system.positions.data(), stars, projection, no_ring);
        for (uint32_t body = 3; body < 3 + ShadowSystem::RING; body += 97) {
            const Vector position = system.positions[body];
            CHECK(unshadowed.visible(body, 0, position) == 1.0);
            CHECK(bare.share(body, 0, position) == shadow.visible(position));
            CHECK_NEAR(unshadowed.share(body, 0, position) * shadow.visible(position),
                    frame.share(body, 0, position), 1e-12);
        }
        double out[Lighting::CHUNK];
        CHECK(unshadowed.shares(Lighting::CHUNK, Lighting::CHUNK, 0,
                &system.positions[Lighting::CHUNK], out));
        CHECK(out[0] == unshadowed.share(Lighting::CHUNK, 0, system.positions[Lighting::CHUNK]));
    }

    // A disc's shadows for its shader. The planet's: its ring's plane and span in camera axes over
    // d_t, the moon no caster while it is beside it
    const Projection turned = Camera({.kind = Projection::Kind::PERSPECTIVE,
                                             .target = system.planet, .distance_m = 2e9,
                                             .yaw_rad = 0.7, .pitch_rad = 0.4, .fov_rad = 0.8},
            {1600.0, 900.0}).projection();
    const double inverse_target = 1.0 / 2e9;
    std::vector<sf::Glsl::Vec4> disc(2);  // appended after what is there
    frame.append_disc(disc, 1, system.planet, system.planet_radius, turned, inverse_target);
    CHECK(disc.size() == 2 + Shadow::DISC_TEXELS);
    const auto near_vec = [](sf::Glsl::Vec4 texel, Vector expected, double tolerance) {
        return std::abs(texel.x - expected.x) <= tolerance
               && std::abs(texel.y - expected.y) <= tolerance
               && std::abs(texel.z - expected.z) <= tolerance;
    };
    CHECK(near_vec(disc[2], turned.camera_offset(ring.normal), 1e-6) && disc[2].w == 1.f);
    CHECK_NEAR(disc[3].x, ring.inner_m * inverse_target * ring.inner_m * inverse_target, 1e-9);
    CHECK_NEAR(disc[3].y / (ring.bins_per_m2() / (inverse_target * inverse_target)), 1.0, 1e-6);
    CHECK(disc[3].z == 0.f && disc[3].w == 0.f);
    CHECK(is(disc[4], 0.f, 0.f, 0.f, 0.f));
    {
        // The moon between the star and the planet: the planet's caster, its centre from the
        // planet's and its radius, then the shadow's axis and the star's distance; the moon's own
        // disc has none. Behind the planet, the planet is the moon's caster. A hidden caster is
        // none, nor is the ring of hidden particles a ring.
        const ShadowSystem eclipse(-2e9 * shadow.axis + Vector(0.0, 0.0, 2e7));
        Shadow::Scene its_scene = eclipse.scene();
        its_scene.measure(eclipse.positions.data(), eclipse.masses.data());
        const Shadow::Frame its =
                its_scene.frame(eclipse.positions.data(), stars, turned, all_visible);
        std::vector<sf::Glsl::Vec4> planet_disc, moon_disc;
        its.append_disc(planet_disc, 1, eclipse.planet, eclipse.planet_radius, turned,
                inverse_target);
        const Shadow::Cone moon_shadow =
                Shadow::cone(eclipse.star, eclipse.positions[2], eclipse.moon_radius);
        CHECK(is(planet_disc[2], 1.f, 0.f, 0.f, 0.f));
        CHECK(near_vec(planet_disc[3],
                turned.camera_offset(eclipse.positions[2] - eclipse.planet) * inverse_target,
                1e-6));
        CHECK_NEAR(planet_disc[3].w, eclipse.moon_radius * inverse_target, 1e-9);
        CHECK(near_vec(planet_disc[4], turned.camera_offset(moon_shadow.axis), 1e-6));
        CHECK_NEAR(planet_disc[4].w / (moon_shadow.distance_m * inverse_target), 1.0, 1e-6);
        CHECK(is(planet_disc[5], 0.f, 0.f, 0.f, 0.f));
        its.append_disc(moon_disc, 2, eclipse.positions[2], eclipse.moon_radius, turned,
                inverse_target);
        CHECK(moon_disc[0].w == 0.f && is(moon_disc[2], 0.f, 0.f, 0.f, 0.f));
        std::vector<uint8_t> no_moon = all_visible;
        no_moon[0] = 0;  // the star's group too: it still lights
        std::vector<sf::Glsl::Vec4> without;
        its_scene.frame(eclipse.positions.data(), stars, turned, no_moon)
                .append_disc(without, 1, eclipse.planet, eclipse.planet_radius, turned,
                        inverse_target);
        CHECK(is(without[2], 0.f, 0.f, 0.f, 0.f) && without[0].w == 1.f);
        std::vector<uint8_t> no_ring = all_visible;
        no_ring[1] = 0;
        without.clear();
        its_scene.frame(eclipse.positions.data(), stars, turned, no_ring)
                .append_disc(without, 1, eclipse.planet, eclipse.planet_radius, turned,
                        inverse_target);
        CHECK(is(without[0], 0.f, 0.f, 0.f, 0.f) && without[2].x == 1.f);

        const ShadowSystem behind(5e8 * shadow.axis);
        Shadow::Scene behind_scene = behind.scene();
        behind_scene.measure(behind.positions.data(), behind.masses.data());
        const Shadow::Frame lunar =
                behind_scene.frame(behind.positions.data(), stars, turned, all_visible);
        moon_disc.clear();
        lunar.append_disc(moon_disc, 2, behind.positions[2], behind.moon_radius, turned,
                inverse_target);
        CHECK(is(moon_disc[2], 1.f, 0.f, 0.f, 0.f));
        CHECK(near_vec(moon_disc[3],
                turned.camera_offset(behind.planet - behind.positions[2]) * inverse_target, 1e-6));
        CHECK_NEAR(moon_disc[3].w, behind.planet_radius * inverse_target, 1e-9);
        planet_disc.clear();
        lunar.append_disc(planet_disc, 1, behind.planet, behind.planet_radius, turned,
                inverse_target);
        CHECK(is(planet_disc[2], 0.f, 0.f, 0.f, 0.f));  // the moon's shadow falls away from it
    }
    {
        // More casters than a disc takes: those that can hide the most of the star, by star
        std::vector<Vector> positions{Vector(), Vector(1e11, 0.0, 0.0),
                Vector(0.0, 1e11, 0.0)};
        std::vector<double> masses{2e30, 1e27, 2e30};
        std::vector<Shadow::Caster> casters{
                {.index = 0, .radius_m = 7e8, .mass = 2e30, .star = true},
                {.index = 1, .radius_m = 7e7, .mass = 1e27, .star = false},
                {.index = 2, .radius_m = 7e8, .mass = 2e30, .star = true}};
        // Six moons on the line from the first star to the planet, the farther from the planet
        // the larger as it sees them, and two on the line from the second
        for (uint32_t k = 0; k < 6; k++) {
            positions.push_back(Vector(1e11 - 1e9 * (k + 1), 0.0, 0.0));
            masses.push_back(1e20);
            casters.push_back({.index = 3 + k, .radius_m = 1e5 * (k + 1) * (k + 1), .mass = 1e20,
                    .star = false});
        }
        for (uint32_t k = 0; k < 2; k++) {
            positions.push_back(
                    positions[1] + (positions[2] - positions[1]).normalized() * (2e9 * (k + 1)));
            masses.push_back(1e20);
            casters.push_back({.index = 9 + k, .radius_m = 4e6, .mass = 1e20, .star = false});
        }
        const std::vector<uint8_t> one_group(positions.size(), 0);
        Shadow::Scene crowd(casters, one_group, {0.0});
        crowd.measure(positions.data(), masses.data());
        const std::vector<Lighting::Star> two{{.position = positions[0], .radius_m = 7e8},
                {.position = positions[2], .radius_m = 7e8}};
        const Shadow::Frame its = crowd.frame(positions.data(), two, turned, {{1}});
        CHECK(its.star_count() == 2);
        std::vector<sf::Glsl::Vec4> texels;
        its.append_disc(texels, 1, positions[1], 7e7, turned, 1.0 / 2e9);
        // The second star's two moons hide the most of it, then the first star's two that look
        // largest
        CHECK(is(texels[2], 2.f, 2.f, 0.f, 0.f));
        const double first = texels[3].w * 2e9, second = texels[5].w * 2e9;
        CHECK_NEAR(std::max(first, second), 3.6e6, 1.0);
        CHECK_NEAR(std::min(first, second), 2.5e6, 1.0);
        CHECK_NEAR(texels[7].w * 2e9, 4e6, 1.0);
        CHECK_NEAR(texels[9].w * 2e9, 4e6, 1.0);
        // A star is a caster too: the planet's disc behind the second star, as the first sees it
        positions[2] = Vector(5e10, 0.0, 0.0);
        const std::vector<Lighting::Star> eclipsing{{.position = positions[0], .radius_m = 7e8},
                {.position = positions[2], .radius_m = 7e8}};
        texels.clear();
        crowd.frame(positions.data(), eclipsing, turned, {{1}})
                .append_disc(texels, 1, positions[1], 7e7, turned, 1.0 / 2e9);
        CHECK(texels[2].x >= 1.f);
        bool star_casts = false;
        for (uint32_t c = 0; c < static_cast<uint32_t>(texels[2].x); c++) {
            star_casts = star_casts || std::abs(texels[3 + 2 * c].w * 2e9 - 7e8) < 100.0;
        }
        CHECK(star_casts);
    }
    {
        // An empty universe, and one without casters
        Shadow::Scene empty({}, {}, {});
        empty.measure(nullptr, nullptr);
        CHECK(!empty.refresh(nullptr, nullptr));
        CHECK(empty.rings().empty() && empty.hosts().empty());
        const std::vector<uint8_t> one_group(500, 0);
        const std::vector<Vector> positions(500, Vector(1.0, 2.0, 3.0));
        const std::vector<double> masses(500, 1.0);
        Shadow::Scene bare({}, one_group, {0.0});
        bare.measure(positions.data(), masses.data());
        CHECK(!bare.refresh(positions.data(), masses.data()));
        const Shadow::Frame its = bare.frame(positions.data(), stars, projection, {{1}});
        double out[Lighting::CHUNK];
        CHECK(!its.shares(0, Lighting::CHUNK, 0, positions.data(), out));
        CHECK(its.share(499, 0, positions[499]) == 1.0);
    }
}

int main() {
    Log::verbosity = Log::Verbosity::ERROR;
    test_srgb();
    test_unit_luminance();
    test_display_hue();
    test_ramps();
    test_body_vertex();
    test_cue();
    test_body_radius();
    test_lighting();
    test_shadow_shares();
    test_shadow_scene();
    test_discs();
    test_render_groups();
    test_other_group();
    test_group_capacity();
    test_visibility();
    test_group_light();
    test_trail_segments();
    test_world_trails();
    test_world_trails_following();
    test_world_trails_cues();
    test_world_trails_sized();
    test_world_trails_apart();
    test_write_velocities();
    test_velocity_quantile();
    test_grid_math();
    test_grid_extent();
    test_tone_curve();
    test_trails();
    test_white_from_histogram();
    test_white_point_light();
    test_quantile_and_smoothing();
    return Check::result();
}
