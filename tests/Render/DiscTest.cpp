#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <vector>

#include "Constants/Constants.hpp"
#include "Render/Cue.hpp"
#include "Render/Disc.hpp"
#include "RenderTest.hpp"


namespace {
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
}  // namespace


void Tests::disc() {
    RUN(test_discs);
}
