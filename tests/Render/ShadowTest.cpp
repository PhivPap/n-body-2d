#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <random>
#include <vector>

#include "Camera/Camera.hpp"
#include "Constants/Constants.hpp"
#include "Render/Cue.hpp"
#include "Render/Lighting.hpp"
#include "Render/Shadow.hpp"
#include "RenderTest.hpp"


namespace {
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
}  // namespace


void Tests::shadow() {
    RUN(test_shadow_shares);
    RUN(test_shadow_scene);
}
