#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <numbers>
#include <numeric>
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
    // A body drawn as a disc: the depth code's top bit, which no positive float's code has
    CHECK(BodyVertex::disc(vertex)
            && Cue::depth_code(std::numeric_limits<float>::max()) < BodyVertex::DISC);
    BodyVertex::set_depth(vertex, Cue::DEPTH_NEUTRAL);
    CHECK(!BodyVertex::disc(vertex));
    BodyVertex::set_depth(vertex, Cue::DEPTH_NEUTRAL | BodyVertex::DISC);
    CHECK(BodyVertex::disc(vertex) && BodyVertex::size(vertex) == 127);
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
            CHECK(std::isnormal(gain) && std::isnormal(AUTO_WHITE_MIN / gain)
                    && std::isnormal(TONE_SOFTENING / gain / 256.f));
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

    // Its bounds: on the axis the circle's; off it those of the outline (where the lines from the
    // eye touch the sphere), sampled
    const std::optional<Disc::Disc> centred = Disc::make(plain, 7, {0.0, 0.0, 10.0}, 1.0, window);
    CHECK(centred && centred->index == 7 && std::abs(centred->radius_px - r_px) < 1e-12
            && std::abs(centred->lo.x - (400.0 - r_px)) < 1e-9
            && std::abs(centred->hi.y - (300.0 + r_px)) < 1e-9
            && centred->area_px == Disc::area_px(persp, {0.0, 0.0, 10.0}, 1.0));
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
            && same(batch.data[1], vec4(1.0, 0.0, 1.0 / centred->area_px, r_px))
            && same(batch.data[2], vec4(400.0, 300.0, 100.0, 0.0))
            && same(batch.data[3], vec4(0.0, 0.0, 1.0, 0.0))
            && same(batch.data[8], vec4(430.0, 280.0, 10.0, 0.0))
            && same(batch.data[9], vec4(0.5, 0.1, 1.0 / flat->area_px, 10.0))
            && same(batch.data[10], vec4(400.0, 300.0, 10.0, 1.0))
            && same(batch.data[11], vec4(0.3, -0.2, 5.0, 1.0)));
    batch.clear();
    CHECK(batch.size() == 0 && batch.indices.empty() && batch.quads.getVertexCount() == 0);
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
            {{30.f, 30.f}, {60.f, 30.f}, 0, false}};  // drawn as a disc: its sweep instead
    sf::VertexArray bodies(sf::PrimitiveType::Points, moves.size());
    std::vector<sf::Vector2f> previous;
    for (size_t i = 0; i < moves.size(); i++) {
        bodies[i].position = moves[i].to;
        bodies[i].texCoords = {3.f * i, -4.f};
        BodyVertex::set_group(bodies[i], moves[i].group);
        previous.push_back(moves[i].from);
    }
    BodyVertex::set_highlight(bodies[8], true);
    BodyVertex::set_depth(bodies[9], 0x3f00 | BodyVertex::DISC);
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
// shows and its age
struct WorldLine {
    sf::Vector2f from, to;
    uint8_t group;
    bool highlighted;
    float velocity, age;
};

std::vector<WorldLine> world_lines(const WorldTrails& trails, ColorMode mode) {
    const sf::VertexArray& segments = trails.segments();
    const bool doppler = mode == ColorMode::DOPPLER;
    std::vector<WorldLine> lines;
    for (size_t k = 0; k + 1 < segments.getVertexCount(); k += 2) {
        const sf::Vertex& a = segments[k];
        const sf::Vertex& b = segments[k + 1];
        lines.push_back({a.position, b.position, BodyVertex::group(b), BodyVertex::highlighted(b),
                doppler ? b.texCoords.y : b.texCoords.x, doppler ? b.texCoords.x : b.texCoords.y});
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
        trails.build(vertices, looks(projection), window, margin, mode, {}, {});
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
            ColorMode::GROUPS, {}, {});
    const std::vector<WorldLine> followed = world_lines(trails, ColorMode::GROUPS);
    bool still = followed.size() == paused.size();
    for (size_t k = 0; still && k < followed.size(); k++) {
        still &= near_point(followed[k].from, paused[k].from)
                 && near_point(followed[k].to, paused[k].to);
    }
    CHECK(still);
    // ...and seen by the same camera, they move by as much
    trails.build(vertices, looks(top_view(Kind::ORTHOGRAPHIC)), window, margin, ColorMode::GROUPS,
            {}, {});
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
            trails.build(vertices, looks(ortho), window, margin + 1.f, ColorMode::GROUPS, {}, {});
            trails.build(vertices, looks(ortho), window, margin, ColorMode::GROUPS, {}, {});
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
                ColorMode::GROUPS, {}, {});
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
            ColorMode::GROUPS, {}, {});
    const float oldest = max_age(world_lines(crowded, ColorMode::GROUPS));
    CHECK(crowded.sample_count() <= WORLD_TRAIL_SAMPLES_MAX && oldest > 29.f && oldest < 30.f);
}

// World trails' cues: every line's newer end with the depth code of its sample's distance from the
// eye (at least its body's radius away; in orthographic its depth behind the front plane), its
// older end with its own, and its body's size cue, or where the body would be drawn at its real
// size (Disc::look()), its disc's light per pixel; neutral depth codes while they aren't worked
// out (Cue::Depth::active), the size cues kept
void test_world_trails_cues() {
    using Kind = Projection::Kind;
    const sf::Vector2f window(800.f, 600.f);
    std::vector<Vector> positions(3), velocities(3);
    sf::VertexArray vertices(sf::PrimitiveType::Points, 3);
    for (uint8_t i = 0; i < 3; i++) {
        BodyVertex::set_group(vertices[i], i);
    }
    WorldTrails trails;
    trails.track({0, 1, 2});
    // Body 0 has a radius of 150 m (the eye inside it, or a disc 150 px wide in orthographic),
    // body 2 of 0.1 m (a point), body 1 none; they move along x, 100 m below the eye
    std::vector<Cue::SizedBody> sized{
            {.index = 0, .size_code = Cue::size_code(4.f), .size_log2 = 4.f, .radius_m = 150.0},
            {.index = 2, .size_code = Cue::size_code(-3.f), .size_log2 = -3.f, .radius_m = 0.1}};
    for (int k = 0; k <= 50; k++) {
        positions[0] = {2.0 * k, 0.0, 0.0};
        positions[1] = {-3.0 * k, 0.0, 0.0};
        positions[2] = {-2.0 * k, 1.0, 0.0};
        trails.update(vertices, {.positions = positions.data(), .velocities = velocities.data(),
                .reference = {}, .frame_time_s = 0.01, .fade_s = 1.0});
    }
    trails.restart();
    trails.update(vertices, {.positions = positions.data(), .velocities = velocities.data(),
            .reference = {}, .frame_time_s = 0.01, .fade_s = 1.0});
    const auto check_lines = [&](const Projection& projection, const Cue::Depth& cue) {
        trails.build(vertices, looks(projection), window, 3.f, ColorMode::GROUPS, cue, sized);
        const sf::VertexArray& lines = trails.segments();
        const bool perspective = projection.kind == Kind::PERSPECTIVE;
        // A line end's sample, from its window position: 1 px a metre at the plane's depth
        const auto camera = [&](const sf::Vertex& end) {
            return Vector(end.position.x - 400.0, 300.0 - end.position.y, 100.0);
        };
        const auto expected_depth = [&](const sf::Vertex& end) {
            const double radius_m = BodyVertex::group(end) == 0 ? 150.0
                                    : BodyVertex::group(end) == 2 ? 0.1
                                                                   : 0.0;
            return cue.active ? cue.code(camera(end), radius_m) : Cue::DEPTH_NEUTRAL;
        };
        // Body 0's disc: inside, a hemisphere of directions; else its area in orthographic
        constexpr double PI = std::numbers::pi;
        const double disc_area_px = perspective ? 2.0 * PI * 1e4 + PI / 12.0
                                                : PI * (150.0 * 150.0 + 1.0 / 12.0);
        const float disc_size = 4.f - static_cast<float>(std::log2(disc_area_px));
        const uint8_t sizes[3] = {Cue::size_code(disc_size + sized[0].light_log2),
                BodyVertex::size(vertices[1]), Cue::size_code(-3.f + sized[1].light_log2)};
        bool all = lines.getVertexCount() > 150;
        for (size_t k = 0; k + 1 < lines.getVertexCount(); k += 2) {
            const sf::Vertex& older = lines[k];
            const sf::Vertex& newer = lines[k + 1];
            all &= BodyVertex::depth(newer) == expected_depth(newer)
                   && BodyVertex::depth(older) == expected_depth(older)
                   && BodyVertex::size(newer) == sizes[BodyVertex::group(newer)];
        }
        return all;
    };
    CHECK(check_lines(top_view(Kind::PERSPECTIVE), Cue::depth(100.0, true)));
    CHECK(check_lines(top_view(Kind::PERSPECTIVE), Cue::depth(100.0, false)));
    CHECK(check_lines(top_view(Kind::ORTHOGRAPHIC), Cue::Depth{}));
    CHECK(check_lines(top_view(Kind::ORTHOGRAPHIC), Cue::orthographic_depth(100.0, 50.0)));
    // A new view of the depths draws them anew
    CHECK(check_lines(top_view(Kind::PERSPECTIVE), Cue::depth(50.0, true)));
    // Lit (Sunlit): a sized body's light this frame (Cue::SizedBody::light_log2), as a point or a
    // disc, and a particle's its vertex's code
    sized[0].light_log2 = -5.f;
    sized[1].light_log2 = -2.f;
    BodyVertex::set_size(vertices[1], Cue::size_code(-7.f));
    CHECK(check_lines(top_view(Kind::PERSPECTIVE), Cue::depth(70.0, true)));
    CHECK(check_lines(top_view(Kind::ORTHOGRAPHIC), Cue::orthographic_depth(70.0, 50.0)));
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
        trails.build(vertices, looks(projection), window, margin, ColorMode::GROUPS, {}, {});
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
    test_write_velocities();
    test_velocity_quantile();
    test_grid_math();
    test_grid_extent();
    test_tone_curve();
    test_trails();
    test_white_from_histogram();
    test_quantile_and_smoothing();
    return Check::result();
}
