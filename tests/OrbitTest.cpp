#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <random>
#include <string>
#include <vector>

#include "Check.hpp"
#include "Config/Config.hpp"
#include "Constants/Constants.hpp"
#include "InputOutput/InputOutput.hpp"
#include "Logger/Logger.hpp"
#include "NamedBodies/NamedBodies.hpp"
#include "Orbit/Orbit.hpp"

using Orbit::Vec;
using Point = sf::Vector2<double>;  // a window position [px]

// Checks that a is within a relative `tolerance` of b
#define CHECK_REL(a, b, tolerance) CHECK_NEAR((a), (b), (tolerance) * std::abs(b))
// Checks that vectors a and b are within `tolerance` of each other
#define CHECK_VEC(a, b, tolerance) CHECK_NEAR(((a) - (b)).length(), 0.0, (tolerance))


namespace {
constexpr double G = Constants::Simulation::G;
constexpr double MU = G * 2e30;  // a star of 2e30 kg
constexpr double PI = std::numbers::pi;
constexpr double INF = std::numeric_limits<double>::infinity();
constexpr double AU = 149'597'870'700;  // m
constexpr double DEG = PI / 180.0;

// The elements of a state that has them
Orbit::Elements elements(Vec rel_pos, Vec rel_vel, double mu = MU) {
    const auto el = Orbit::elements(rel_pos, rel_vel, mu);
    CHECK(el.has_value());
    return el.value_or(Orbit::Elements{});
}

// A rotation, as the images of the axes
struct Rotation {
    Vec x, y, z;

    Vec operator()(Vec v) const {
        return v.x * x + v.y * y + v.z * z;
    }
};

// The rotation that orients an orbit: about z by the longitude of the ascending node, about x by
// the inclination and about z by the argument of periapsis, which takes x and y to P and Q
Rotation orientation(double node, double inclination, double argument) {
    const double cn = std::cos(node), sn = std::sin(node), ci = std::cos(inclination);
    const double si = std::sin(inclination), ca = std::cos(argument), sa = std::sin(argument);
    return {{cn * ca - sn * sa * ci, sn * ca + cn * sa * ci, sa * si},
            {-cn * sa - sn * ca * ci, -sn * sa + cn * ca * ci, ca * si}, {sn * si, -cn * si, ci}};
}

// The state at true anomaly `nu` on an orbit of eccentricity `e` and semi-latus rectum `p`, with
// its periapsis along +x, moving counter-clockwise in the x-y plane seen from +z, or oriented by
// `rotation`
std::pair<Vec, Vec> state_at(double e, double p, double nu,
        const Rotation& rotation = {{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}},
        double mu = MU) {
    const Vec pos = p / (1.0 + e * std::cos(nu)) * Vec(std::cos(nu), std::sin(nu), 0.0);
    const Vec vel = std::sqrt(mu / p) * Vec(-std::sin(nu), e + std::cos(nu), 0.0);
    return {rotation(pos), rotation(vel)};
}

// The difference of two angles, in [-pi, pi]
double angle_between(double a, double b) {
    return std::remainder(a - b, 2.0 * PI);
}

// The angle of a direction in the x-y plane, from +x towards +y
double angle_of(Vec direction) {
    return std::atan2(direction.y, direction.x);
}

// The window of the tracing tests
constexpr sf::Vector2f WINDOW(1600.f, 900.f);

// An orthographic top view: the x-y plane seen from -z, with world `corner` at the window's
// top-left corner and world +y down the window
Projection top_view(Vec corner, double ppm) {
    return {.kind = Projection::Kind::ORTHOGRAPHIC, .eye = corner, .right = {1.0, 0.0, 0.0},
            .down = {0.0, 1.0, 0.0}, .forward = {0.0, 0.0, 1.0}, .scale = ppm, .axis_px = {},
            .near_m = 0.0, .reference_scale = ppm};
}

// A camera turned around `target` at `distance`, from the azimuth `yaw` (from +x towards +y) and
// the elevation `pitch`, with a 45 degree vertical field of view and the near plane at 1e-3 of the
// distance; orthographic projections keep the target's scale
Projection camera_view(Projection::Kind kind, Vec target, double distance, double yaw,
        double pitch) {
    const Vec eye = target
                    + distance
                              * Vec(std::cos(pitch) * std::cos(yaw),
                                      std::cos(pitch) * std::sin(yaw), std::sin(pitch));
    const Vec forward = (target - eye) / distance, right(-std::sin(yaw), std::cos(yaw), 0.0);
    const double focal_px = WINDOW.y / 2.0 / std::tan(PI / 8.0);
    const bool perspective = kind == Projection::Kind::PERSPECTIVE;
    return {.kind = kind, .eye = eye, .right = right, .down = forward.cross(right),
            .forward = forward, .scale = perspective ? focal_px : focal_px / distance,
            .axis_px = Point(WINDOW) / 2.0, .near_m = 1e-3 * distance,
            .reference_scale = focal_px / distance};
}

// Time from true anomaly nu0 to nu1 on that orbit: the integral of r^2 / h, by Simpson's rule
double time_between(double e, double p, double nu0, double nu1) {
    constexpr int INTERVALS = 20'000;
    const double h = std::sqrt(MU * p);
    const auto dt_dnu = [&](double nu) {
        const double r = p / (1.0 + e * std::cos(nu));
        return r * r / h;
    };
    const double step = (nu1 - nu0) / INTERVALS;
    double sum = dt_dnu(nu0) + dt_dnu(nu1);
    for (int i = 1; i < INTERVALS; i++) {
        sum += (i % 2 == 1 ? 4.0 : 2.0) * dt_dnu(nu0 + i * step);
    }
    return sum * step / 3.0;
}

// Length along an orbit of eccentricity e and semi-latus rectum p from true anomaly nu0 to nu1:
// the integral of ds/dnu = p sqrt(1 + 2 e cos(nu) + e^2) / (1 + e cos(nu))^2, by Simpson's rule
double length_between(double e, double p, double nu0, double nu1) {
    constexpr int INTERVALS = 200'000;
    const auto ds_dnu = [&](double nu) {
        const double d = 1.0 + e * std::cos(nu);
        return p * std::sqrt(1.0 + 2.0 * e * std::cos(nu) + e * e) / (d * d);
    };
    const double step = (nu1 - nu0) / INTERVALS;
    double sum = ds_dnu(nu0) + ds_dnu(nu1);
    for (int i = 1; i < INTERVALS; i++) {
        sum += (i % 2 == 1 ? 4.0 : 2.0) * ds_dnu(nu0 + i * step);
    }
    return sum * step / 3.0;
}

void test_circular() {
    const double r = 1.5e11, speed = std::sqrt(MU / r);
    const Orbit::Elements el = elements({r, 0.0, 0.0}, {0.0, speed, 0.0});
    CHECK(el.eccentricity <= 1e-12);
    CHECK_REL(el.semi_major_axis, r, 1e-12);
    CHECK_REL(el.semi_latus_rectum, r, 1e-12);
    CHECK_REL(el.periapsis, r, 1e-12);
    CHECK_REL(el.apoapsis, r, 1e-12);
    CHECK_REL(el.period, 2.0 * PI * std::sqrt(r * r * r / MU), 1e-12);
    CHECK(el.angular_momentum.z > 0.0 && el.closed());
    CHECK_REL(el.angular_momentum_norm, r * speed, 1e-15);
    CHECK(el.time_to_periapsis >= 0.0 && el.time_to_periapsis <= el.period);

    const Orbit::Elements retrograde = elements({r, 0.0, 0.0}, {0.0, -speed, 0.0});
    CHECK(retrograde.angular_momentum.z < 0.0);
    CHECK_REL(retrograde.semi_major_axis, el.semi_major_axis, 1e-12);
    CHECK_NEAR(retrograde.eccentricity, el.eccentricity, 1e-12);
}

void test_ellipse() {
    const double q = 1e11, e = 0.5, speed = std::sqrt(MU * (1.0 + e) / q);
    const Orbit::Elements el = elements({q, 0.0, 0.0}, {0.0, speed, 0.0});
    CHECK_NEAR(el.eccentricity, e, 1e-12);
    CHECK_REL(el.semi_major_axis, 2e11, 1e-12);
    CHECK_REL(el.apoapsis, 3e11, 1e-12);
    CHECK_VEC(el.perifocal_p, Vec(1.0, 0.0, 0.0), 1e-12);
    CHECK_VEC(el.perifocal_q, Vec(0.0, 1.0, 0.0), 1e-12);
    CHECK_NEAR(el.true_anomaly, 0.0, 1e-12);
    CHECK(std::min(el.time_to_periapsis, el.period - el.time_to_periapsis) <= 1e-6 * el.period);

    // The same orbit rotated, either way round
    const double theta = 0.5236;
    const Vec dir(std::cos(theta), std::sin(theta), 0.0);
    const Vec normal(-std::sin(theta), std::cos(theta), 0.0);
    const Orbit::Elements rotated = elements(q * dir, speed * normal);
    CHECK_NEAR(angle_of(rotated.perifocal_p), theta, 1e-12);
    CHECK_NEAR(rotated.true_anomaly, 0.0, 1e-12);
    const Orbit::Elements reversed = elements(q * dir, -speed * normal);
    CHECK(reversed.angular_momentum.z < 0.0);
    CHECK_NEAR(angle_of(reversed.perifocal_p), theta, 1e-12);
    CHECK_VEC(reversed.perifocal_q, -normal, 1e-12);  // ahead in the direction of motion
    CHECK_NEAR(reversed.true_anomaly, 0.0, 1e-12);
}

// States built from elements, the time to periapsis against a numeric integral
void test_from_elements() {
    const double e = 0.3, p = 1.2e11;
    for (const double nu0 : {2.0, -1.0, 3.1}) {
        const auto [pos, vel] = state_at(e, p, nu0);
        const Orbit::Elements el = elements(pos, vel);
        CHECK_NEAR(el.eccentricity, e, 1e-10);
        CHECK_REL(el.semi_latus_rectum, p, 1e-10);
        CHECK_NEAR(el.true_anomaly, nu0, 1e-10);
        CHECK_NEAR((el.position_at(el.true_anomaly) - pos).length(), 0.0, 1e-10 * pos.length());
        CHECK_REL(el.time_to_periapsis, time_between(e, p, nu0, nu0 > 0.0 ? 2.0 * PI : 0.0),
                1e-8);
    }

    // Retrograde: the true anomaly still grows in the direction of motion
    const auto [pos, vel] = state_at(e, p, 2.0);
    const Orbit::Elements el = elements({pos.x, -pos.y, 0.0}, {vel.x, -vel.y, 0.0});
    CHECK(el.angular_momentum.z < 0.0);
    CHECK_NEAR(el.true_anomaly, 2.0, 1e-10);
    CHECK_NEAR((el.position_at(2.0) - Vec(pos.x, -pos.y, 0.0)).length(), 0.0,
            1e-10 * pos.length());
}

void test_hyperbola() {
    const double e = 1.5, q = 1e11, p = q * (1.0 + e);
    const Orbit::Elements el = elements({q, 0.0, 0.0}, {0.0, std::sqrt(MU * (1.0 + e) / q), 0.0});
    CHECK(!el.closed());
    CHECK_NEAR(el.eccentricity, e, 1e-12);
    CHECK_REL(el.semi_major_axis, -2e11, 1e-12);
    CHECK(el.apoapsis == INF && el.period == INF);
    CHECK_REL(el.excess_speed, std::sqrt(MU * (e - 1.0) / q), 1e-10);

    const auto [pos_in, vel_in] = state_at(e, p, -1.0);
    const Orbit::Elements incoming = elements(pos_in, vel_in);
    CHECK_NEAR(incoming.true_anomaly, -1.0, 1e-10);
    CHECK_REL(incoming.time_to_periapsis, time_between(e, p, -1.0, 0.0), 1e-8);

    const auto [pos_out, vel_out] = state_at(e, p, 1.0);
    CHECK(elements(pos_out, vel_out).time_to_periapsis == INF);
}

// Barker's equation, whichever side of e = 1 rounding puts the state on
void test_parabola() {
    const double p = 2e11;
    for (const double nu0 : {-PI / 2.0, -0.3, -2.5}) {
        const auto [pos, vel] = state_at(1.0, p, nu0);
        const Orbit::Elements el = elements(pos, vel);
        const double D = std::tan(nu0 / 2.0);
        CHECK_NEAR(el.eccentricity, 1.0, 1e-12);
        CHECK_REL(el.time_to_periapsis, -0.5 * std::sqrt(p * p * p / MU) * (D + D * D * D / 3.0),
                1e-9);
        CHECK(el.excess_speed <= 1e-6 * el.speed);
    }
    const auto [pos, vel] = state_at(1.0, p, -PI / 2.0);
    CHECK_REL(elements(pos, vel).time_to_periapsis, 2.0 / 3.0 * std::sqrt(p * p * p / MU), 1e-9);

    // Barely closed and barely open orbits agree with it
    for (const double e : {1.0 - 1e-9, 1.0 + 1e-9, 1.0 + 1e-5}) {
        const auto [pos_e, vel_e] = state_at(e, p, -PI / 2.0);
        const Orbit::Elements el = elements(pos_e, vel_e);
        CHECK(el.closed() == (e < 1.0));
        CHECK_REL(el.time_to_periapsis, time_between(e, p, -PI / 2.0, 0.0), 1e-8);
    }
}

void test_arc_length() {
    const double p = 1e11;
    const auto arc_length = [p](double e, double nu) {
        Orbit::Elements el;
        el.eccentricity = e;
        el.semi_latus_rectum = p;
        el.semi_major_axis = e == 1.0 ? INF : p / ((1.0 - e) * (1.0 + e));
        return Orbit::arc_length(el, nu);
    };
    // Ellipses, on to several turns, and before the periapsis
    for (const double e : {0.0, 0.3, 0.9, 0.999}) {
        for (const double nu : {0.4, 2.0, 3.1, -1.2, 2.0 * PI - 0.3, 2.0 * PI + 1.0}) {
            CHECK_REL(arc_length(e, nu), length_between(e, p, 0.0, nu), 1e-9);
        }
    }
    CHECK_REL(arc_length(0.0, 2.0 * PI), 2.0 * PI * p, 1e-14);
    // Hyperbolas, within their asymptotes
    for (const double e : {1.5, 3.0}) {
        for (const double nu : {0.5, -1.0, 1.6}) {
            CHECK_REL(arc_length(e, nu), length_between(e, p, 0.0, nu), 1e-9);
        }
    }
    // Near e = 1 both sides tend to the parabola, without losing precision
    for (const double e : {1.0 - 1e-12, 1.0, 1.0 + 1e-12}) {
        for (const double nu : {0.5, -2.0, 2.5}) {
            CHECK_REL(arc_length(e, nu), length_between(1.0, p, 0.0, nu), 1e-9);
        }
    }
    for (const double e : {0.0, 0.5, 1.0, 2.0}) {
        CHECK(arc_length(e, 0.0) == 0.0);
        CHECK_NEAR(arc_length(e, -0.7), -arc_length(e, 0.7), 1e-15 * p);
    }
}

// Time to fall from r to the focus along a radial orbit of semi-major axis a (< 0 if unbound), from
// r = a (1 - cos(E)) or r = -a (cosh(F) - 1)
double radial_fall_time(double r, double a) {
    if (a > 0.0) {
        const double E = 2.0 * std::atan2(std::sqrt(r / (2.0 * a)),
                                       std::sqrt(std::max(0.0, 1.0 - r / (2.0 * a))));
        return std::sqrt(a * a * a / MU) * (E - std::sin(E));
    }
    const double F = std::acosh(1.0 - r / a);
    return std::sqrt(-a * a * a / MU) * (std::sinh(F) - F);
}

// Nearly radial orbits, as of bodies released at rest, have e = 1 to double precision: the energy
// tells them apart, and gives their size
void test_nearly_radial() {
    const double r = AU;
    for (const double radial_speed : {-1e4, -1e3, 0.0, 1e3}) {
        const Vec vel(radial_speed, 1e-6, 0.0);
        const Orbit::Elements el = elements({r, 0.0, 0.0}, vel);
        const double energy = vel.lengthSquared() / 2.0 - MU / r, a = -MU / (2.0 * energy);
        CHECK(el.closed() && el.eccentricity < 1.0);
        CHECK_REL(el.semi_major_axis, a, 1e-12);
        CHECK_REL(el.apoapsis, 2.0 * a - el.periapsis, 1e-12);
        CHECK_REL(el.period, 2.0 * PI * std::sqrt(a * a * a / MU), 1e-12);
        // Falling in, or out to the apoapsis and back
        const double fall = radial_fall_time(r, a);
        CHECK_REL(el.time_to_periapsis, radial_speed <= 0.0 ? fall : el.period - fall, 1e-8);
    }
    // Falling faster than the escape speed
    const Orbit::Elements open = elements({r, 0.0, 0.0}, {-6e4, 1e-6, 0.0});
    const double a = -MU / (2.0 * ((6e4 * 6e4 + 1e-12) / 2.0 - MU / r));
    CHECK(!open.closed() && open.eccentricity > 1.0);
    CHECK_REL(open.semi_major_axis, a, 1e-12);
    CHECK_REL(open.time_to_periapsis, radial_fall_time(r, a), 1e-8);
    CHECK(elements({r, 0.0, 0.0}, {6e4, 1e-6, 0.0}).time_to_periapsis == INF);

    // Drawn as a line from the focus out to the apoapsis, or as far out as open orbits go, and back
    const double ppm = 1e-9;
    const Projection projection = top_view(-Vec(800.0, 450.0, 0.0) / ppm, ppm);
    for (const Vec vel : {Vec(1e3, 1e-6, 0.0), Vec(-6e4, 1e-6, 0.0)}) {
        const Orbit::Elements el = elements({r, 0.0, 0.0}, vel);
        std::vector<Orbit::Segment> segments;
        Orbit::trace(el, {}, projection, {1600.f, 900.f}, segments, 0.5, 2.0);
        double length = 0.0, farthest = 0.0;
        for (const auto& segment : segments) {
            CHECK(std::isfinite(segment.arc_a_px) && std::isfinite(segment.arc_b_px));
            for (const sf::Vector2f end : {segment.a, segment.b}) {
                CHECK(std::isfinite(end.x) && std::isfinite(end.y));
                farthest = std::max(farthest, (Point(end) - Point(800.0, 450.0)).length());
            }
            length += (segment.b - segment.a).length();
        }
        CHECK(Orbit::extent(el) == (el.closed() ? el.apoapsis : 4.0 * r));
        CHECK_NEAR(farthest, Orbit::extent(el) * ppm, 0.5);
        CHECK_NEAR(length, 2.0 * Orbit::extent(el) * ppm, 1.0);
        sf::VertexArray dashes(sf::PrimitiveType::Lines);
        Orbit::append_dashes(segments, 8.f, 6.f, sf::Color::White, dashes);
        CHECK(dashes.getVertexCount() >= 40);
    }
}

// Near parabolic orbits far out, where Barker's equation is off by (e - 1) tan^2(nu / 2)
void test_far_near_parabolic() {
    const double p = 1e11, r = 6.7e5 * p;
    for (const double excess : {5e-7, 2e-6, 1e-3}) {
        const double e = 1.0 + excess;
        const double nu = -std::acos((p / r - 1.0) / e);  // incoming
        const auto [pos, vel] = state_at(e, p, nu);
        // The hyperbolic Kepler equation, in extended precision
        const long double E = e, a = p / ((E - 1.0L) * (E + 1.0L));
        const long double F = 2.0L * std::atanh(std::sqrt((E - 1.0L) / (E + 1.0L))
                                                * std::tan(static_cast<long double>(nu) / 2.0L));
        const long double time = -(E * std::sinh(F) - F) * a * std::sqrt(a / MU);
        CHECK_REL(elements(pos, vel).time_to_periapsis, static_cast<double>(time), 1e-8);
    }
}

// At the periapsis, the next one is now, not in -0 s; a circular orbit's is where the body is
void test_time_to_periapsis_edges() {
    const double q = 1e11;
    const Orbit::Elements el = elements({q, 0.0, 0.0}, {0.0, std::sqrt(MU * 1.5 / q), 0.0});
    CHECK(el.time_to_periapsis == 0.0 && !std::signbit(el.time_to_periapsis));
    const double r = 1.5e11, speed = std::sqrt(MU / r);
    for (const double angle : {0.0, 0.3, 1.0, 2.0, -2.5}) {
        const Vec dir(std::cos(angle), std::sin(angle), 0.0);
        const Orbit::Elements circular = elements(r * dir, speed * Vec(-dir.y, dir.x, 0.0));
        CHECK(circular.true_anomaly == 0.0 && circular.time_to_periapsis == 0.0);
        CHECK_VEC(circular.perifocal_p, dir, 1e-15);
    }
}

void test_degenerate() {
    const Vec pos(1.5e11, 0.0, 0.0), vel(0.0, 3e4, 0.0);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    CHECK(!Orbit::elements({}, vel, MU));
    CHECK(!Orbit::elements(pos, vel, 0.0));
    CHECK(!Orbit::elements(pos, vel, -MU));
    CHECK(!Orbit::elements(pos, vel, nan));
    CHECK(!Orbit::elements({nan, 0.0, 0.0}, vel, MU));
    CHECK(!Orbit::elements({0.0, 0.0, nan}, vel, MU));
    CHECK(!Orbit::elements(pos, {0.0, nan, 0.0}, MU));
    CHECK(!Orbit::elements(pos, {0.0, 0.0, nan}, MU));
    CHECK(!Orbit::elements(pos, {INF, 0.0, 0.0}, MU));
    // Radial motion has no conic, along any axis
    CHECK(!Orbit::elements(pos, {-3e4, 0.0, 0.0}, MU));
    CHECK(!Orbit::elements(pos, {}, MU));
    CHECK(!Orbit::elements({0.0, 0.0, 1e11}, {0.0, 0.0, 2e4}, MU));
}

// What turning a state keeps to about 1e-12: everything; for orbits near e = 1 all but the
// energy and what it gives (a, the period), whose digits cancel in v^2 / 2 - mu / r; for nearly
// radial orbits all but what their tiny angular momentum gives (p, the periapsis, the
// orientation and the anomaly), whose digits cancel in r x v
enum class Kept { ALL, NOT_ENERGY, NOT_ANGULAR_MOMENTUM };

// Whether a is within a relative `tolerance` of b, or equal to it (infinities)
bool same(double a, double b, double tolerance) {
    return a == b || std::abs(a - b) <= tolerance * std::abs(b);
}

// A state's elements, against those of the same state turned by random rotations: its shape, size,
// times and anomaly unchanged to `tolerance`, its orientation turned along
void check_rotated(std::pair<Vec, Vec> state, Kept kept = Kept::ALL, double tolerance = 1e-12) {
    const auto [pos, vel] = state;
    const Orbit::Elements flat = elements(pos, vel);
    std::mt19937_64 random(1);
    std::uniform_real_distribution<double> turn(0.0, 2.0 * PI), cosine(-1.0, 1.0);
    for (int k = 0; k < 16; k++) {
        const Rotation rotation =
                orientation(turn(random), std::acos(cosine(random)), turn(random));
        const Orbit::Elements el = elements(rotation(pos), rotation(vel));
        CHECK_NEAR(el.eccentricity, flat.eccentricity, tolerance);
        // At a periapsis, the next one is now or a period on
        CHECK(flat.closed() ? std::abs(std::remainder(el.time_to_periapsis
                                                              - flat.time_to_periapsis,
                                      flat.period))
                                      <= tolerance * flat.period
                            : same(el.time_to_periapsis, flat.time_to_periapsis,
                                      kept == Kept::NOT_ENERGY ? 1e-9 : tolerance));
        if (kept != Kept::NOT_ENERGY) {
            CHECK(el.closed() == flat.closed());
            CHECK(same(el.semi_major_axis, flat.semi_major_axis, tolerance));
            CHECK(same(el.apoapsis, flat.apoapsis, tolerance));
            CHECK(same(el.period, flat.period, tolerance));
            CHECK_NEAR(el.excess_speed, flat.excess_speed, tolerance * flat.speed);
        }
        if (kept != Kept::NOT_ANGULAR_MOMENTUM) {
            CHECK_REL(el.semi_latus_rectum, flat.semi_latus_rectum, tolerance);
            CHECK_REL(el.periapsis, flat.periapsis, tolerance);
            CHECK_REL(el.angular_momentum_norm, flat.angular_momentum_norm, tolerance);
            CHECK_VEC(el.angular_momentum, rotation(flat.angular_momentum),
                    tolerance * flat.angular_momentum_norm);
            CHECK_VEC(el.perifocal_p, rotation(flat.perifocal_p), tolerance);
            CHECK_VEC(el.perifocal_q, rotation(flat.perifocal_q), tolerance);
            CHECK_NEAR(angle_between(el.true_anomaly, flat.true_anomaly), 0.0, tolerance);
        }
    }
}

// The closed-form cases above, turned
void test_rotated() {
    const double r = 1.5e11;
    check_rotated({{r, 0.0, 0.0}, {0.0, std::sqrt(MU / r), 0.0}});
    for (const double nu : {0.7, 2.0, -1.0, 3.1}) {
        check_rotated(state_at(0.5, 1.5e11, nu));
        check_rotated(state_at(0.3, 1.2e11, nu));
    }
    for (const double nu : {-1.0, 0.3, 1.0}) {
        check_rotated(state_at(1.5, 2.5e11, nu));
    }
    for (const double nu : {-PI / 2.0, -0.3, -2.5}) {
        check_rotated(state_at(1.0, 2e11, nu), Kept::NOT_ENERGY);
    }
    for (const double e : {1.0 - 1e-9, 1.0 + 1e-9, 1.0 + 1e-5}) {
        check_rotated(state_at(e, 2e11, -PI / 2.0), Kept::NOT_ENERGY);
    }
    for (const double radial_speed : {-1e4, -1e3, 0.0, 1e3, -6e4, 6e4}) {
        check_rotated({{AU, 0.0, 0.0}, {radial_speed, 1e-6, 0.0}}, Kept::NOT_ANGULAR_MOMENTUM);
    }
    // Far out on near parabolic orbits, moving within 0.05 degrees of straight out, r x v loses
    // four digits of the angular momentum
    const double p = 1e11;
    for (const double excess : {5e-7, 2e-6, 1e-3}) {
        const double e = 1.0 + excess;
        check_rotated(state_at(e, p, -std::acos((p / (6.7e5 * p) - 1.0) / e)), Kept::ALL, 1e-10);
    }
}

// Orbits oriented by known angles: the inclination, the ascending node and the argument of
// periapsis come out as constructed, and so do the perifocal basis and the true anomaly
void test_orientation() {
    const double e = 0.3, p = 1.2e11;
    const auto check = [&](double node, double inclination, double argument, double nu) {
        const Rotation rotation = orientation(node, inclination, argument);
        const auto [pos, vel] = state_at(e, p, nu, rotation);
        const Orbit::Elements el = elements(pos, vel);
        CHECK_NEAR(el.inclination, inclination, 1e-12);
        CHECK_VEC(el.perifocal_p, rotation.x, 1e-12);
        CHECK_VEC(el.perifocal_q, rotation.y, 1e-12);
        CHECK_VEC(el.angular_momentum / el.angular_momentum_norm, rotation.z, 1e-12);
        CHECK_NEAR(angle_between(el.true_anomaly, nu), 0.0, 1e-12);
        CHECK(el.ascending_node && el.argument_of_periapsis);
        if (el.ascending_node && el.argument_of_periapsis) {
            CHECK(*el.ascending_node >= 0.0 && *el.ascending_node < 2.0 * PI);
            CHECK(*el.argument_of_periapsis >= 0.0 && *el.argument_of_periapsis < 2.0 * PI);
            // Ill-conditioned close to the x-y plane, by 1 / sin(i)
            const double tolerance = 1e-14 / std::sin(inclination) + 1e-12;
            CHECK_NEAR(angle_between(*el.ascending_node, node), 0.0, tolerance);
            CHECK_NEAR(angle_between(*el.argument_of_periapsis, argument), 0.0, tolerance);
        }
    };
    std::mt19937_64 random(2);
    std::uniform_real_distribution<double> turn(0.0, 2.0 * PI), cosine(-1.0, 1.0);
    for (int k = 0; k < 64; k++) {
        const double node = turn(random), inclination = std::acos(cosine(random));
        check(node, inclination, turn(random), turn(random) - PI);
    }
    // Polar, and retrograde like Triton
    check(0.6, PI / 2.0, 1.3, 2.2);
    check(3.9, 157.0 * PI / 180.0, 0.2, -0.8);
    // Barely out of the x-y plane: its node is still defined
    check(1.1, 1e-9, 2.0, 0.5);
    // The node a hair before +x, where atan2 gives a tiny negative angle: 0, not 2 pi
    const Orbit::Elements hair = elements({AU, -1e-20 * AU, 0.0}, {0.0, 2.5e4, 2.5e4});
    CHECK(hair.ascending_node && hair.argument_of_periapsis);
    if (hair.ascending_node && hair.argument_of_periapsis) {
        CHECK(*hair.ascending_node == 0.0);
        CHECK(*hair.argument_of_periapsis >= 0.0 && *hair.argument_of_periapsis < 2.0 * PI);
    }
}

// Orbits in the x-y plane, either way round, have no ascending node to measure an argument of
// periapsis from, also if rounding tilts them by less than 1e-12 rad; a circular orbit's
// periapsis is where the body is, as far from the node as the body
void test_equatorial() {
    const double e = 0.3, p = 1.2e11;
    for (const double inclination : {0.0, PI, 1e-13, PI - 1e-13}) {
        const Rotation rotation = orientation(0.4, inclination, 1.2);
        const auto [pos, vel] = state_at(e, p, 0.9, rotation);
        const Orbit::Elements el = elements(pos, vel);
        CHECK_NEAR(el.inclination, inclination, 1e-12);
        CHECK(!el.ascending_node && !el.argument_of_periapsis);
        CHECK_VEC(el.perifocal_p, rotation.x, 1e-12);
        CHECK_NEAR(el.true_anomaly, 0.9, 1e-12);
    }
    const Orbit::Elements prograde = elements({AU, 0.0, 0.0}, {0.0, 3e4, 0.0});
    const Orbit::Elements retrograde = elements({AU, 0.0, 0.0}, {0.0, -3e4, 0.0});
    CHECK(prograde.inclination == 0.0 && retrograde.inclination == PI);

    const auto [pos, vel] = state_at(0.0, p, 0.7, orientation(0.4, 0.5, 1.2));
    const Orbit::Elements circular = elements(pos, vel);
    CHECK(circular.eccentricity < 1e-12 && circular.true_anomaly == 0.0);
    CHECK_VEC(circular.perifocal_p, pos / pos.length(), 1e-15);
    CHECK(circular.argument_of_periapsis
            && std::abs(angle_between(*circular.argument_of_periapsis, 1.2 + 0.7)) <= 1e-12);
}

// A hand-made system, with the bodies' primaries. Positions are all that primaries need.
struct System {
    std::vector<std::string> ids;
    std::vector<double> mass;
    std::vector<Vec> pos, vel;
    std::vector<uint32_t> named;
    std::vector<int32_t> primaries;

    System() {
        const auto add = [this](const char* id, double m, Vec p) {
            ids.push_back(id);
            mass.push_back(m);
            pos.push_back(p);
            vel.push_back({});
        };
        add("Sun", 2e30, {});
        add("Earth", 6e24, {1.5e11, 0.0, 0.0});
        add("Moon", 7.3e22, pos[1] + Vec(3.84e8, 0.0, 0.0));
        add("Mars", 6.4e23, {-2.28e11, 0.0, 0.0});
        add("Phobos", 1.07e16, pos[3] + Vec(0.0, 9.4e6, 0.0));
        add("Pluto", 1.3e22, {0.0, 5.9e12, 0.0});
        add("Charon", 1.6e21, pos[5] + Vec(1.96e7, 0.0, 0.0));
        add("Nix", 4.5e16, pos[5] + Vec(0.0, 4.87e7, 0.0));
        add("probe", 0.0, pos[3] + Vec(2e8, 0.0, 0.0));
        named = {0, 1, 3, 2, 5, 6, 7, 4, 8};  // most massive first
        primaries = Orbit::find_primaries(named, mass.data(), pos.data());
    }

    uint32_t index(const std::string& id) const {
        return static_cast<uint32_t>(std::find(ids.begin(), ids.end(), id) - ids.begin());
    }

    uint32_t rank(const std::string& id) const {
        return static_cast<uint32_t>(std::find(named.begin(), named.end(), index(id))
                                     - named.begin());
    }

    // The id of a body's primary, "" for none
    std::string primary_of(const std::string& id) const {
        const int32_t primary = primaries[rank(id)];
        return primary < 0 ? "" : ids[named[primary]];
    }

    // The ids of a body's satellites, most massive first
    std::vector<std::string> satellites_of(const std::string& id) const {
        std::vector<std::string> satellites;
        for (const uint32_t satellite : Orbit::find_satellites(rank(id), named, primaries,
                     mass.data(), pos.data())) {
            satellites.push_back(ids[named[satellite]]);
        }
        return satellites;
    }

    // The attractor of the bodies in `selection`, treated as one body
    std::optional<Orbit::Attractor> attractor(const std::vector<std::string>& selection) const {
        std::vector<uint32_t> members;
        std::vector<uint8_t> excluded(named.size(), 0);
        for (const auto& id : selection) {
            members.push_back(index(id));
            excluded[rank(id)] = 1;
        }
        const Orbit::Target target =
                Orbit::barycentre(members, mass.data(), pos.data(), vel.data());
        return Orbit::find_attractor(target, named, primaries, mass.data(), pos.data(), vel.data(),
                excluded);
    }
};

void test_primaries() {
    const System system;
    CHECK(system.primaries.size() == system.named.size());
    for (const char* id : {"Earth", "Mars", "Pluto"}) {
        CHECK(system.primary_of(id) == "Sun");
    }
    CHECK(system.primary_of("Moon") == "Earth");
    CHECK(system.primary_of("Phobos") == "Mars");
    CHECK(system.primary_of("Charon") == "Pluto");
    CHECK(system.primary_of("Nix") == "Pluto");
    CHECK(system.primary_of("probe") == "Mars");
    CHECK(system.primary_of("Sun") == "");
}

void test_attractors() {
    const System system;
    const uint32_t pluto = system.index("Pluto"), charon = system.index("Charon");

    const auto nix = system.attractor({"Nix"});
    CHECK(nix && nix->primary == pluto && nix->inner_count == 1);
    if (nix) {
        const double mass = system.mass[pluto] + system.mass[charon];
        const Vec barycentre =
                (system.mass[pluto] * system.pos[pluto] + system.mass[charon] * system.pos[charon])
                / mass;
        CHECK_REL(nix->mass, mass, 1e-15);
        CHECK_NEAR((nix->pos - barycentre).length(), 0.0, 1e-14 * barycentre.length());
    }

    const auto earth_moon = system.attractor({"Earth", "Moon"});
    CHECK(earth_moon && earth_moon->primary == system.index("Sun") && earth_moon->inner_count == 0);
    // The Moon's chain of primaries passes through the target
    const auto earth = system.attractor({"Earth"});
    CHECK(earth && earth->primary == system.index("Sun") && earth->inner_count == 0);
    CHECK(!system.attractor({"Sun"}));
}

void test_satellites() {
    const System system;
    using Ids = std::vector<std::string>;
    CHECK(system.satellites_of("Earth") == Ids({"Moon"}));
    CHECK(system.satellites_of("Pluto") == Ids({"Charon", "Nix"}));
    CHECK(system.satellites_of("Mars") == Ids({"Phobos", "probe"}));
    CHECK(system.satellites_of("Sun").size() == 8);
    CHECK(system.satellites_of("Moon").empty() && system.satellites_of("probe").empty());

    // Barycentres, by mass or, for massless bodies, plain means
    const Orbit::Target earth_moon = Orbit::barycentre(std::vector<uint32_t>{2, 1},
            system.mass.data(), system.pos.data(), system.vel.data());
    CHECK_REL(earth_moon.mass, 6e24 + 7.3e22, 1e-15);
    CHECK(earth_moon.heaviest == 1);
    CHECK_REL(earth_moon.pos.x, 1.5e11 + 3.84e8 * 7.3e22 / (6e24 + 7.3e22), 1e-15);
    const std::vector<double> massless(2, 0.0);
    const std::vector<Vec> points = {{1.0, 2.0, -3.0}, {3.0, 6.0, 5.0}};
    const Orbit::Target mean = Orbit::barycentre(std::vector<uint32_t>{0, 1}, massless.data(),
            points.data(), points.data());
    CHECK(mean.mass == 0.0 && mean.pos == Vec(2.0, 4.0, 1.0) && mean.vel == Vec(2.0, 4.0, 1.0));
    CHECK(mean.heaviest == 0);
}

// The bodies of `named` (ranks) that `excluded` marks, as a mask by rank
std::vector<uint8_t> mask(size_t size, std::initializer_list<uint32_t> excluded) {
    std::vector<uint8_t> flags(size, 0);
    for (const uint32_t rank : excluded) {
        flags[rank] = 1;
    }
    return flags;
}

// Equal-mass stars: the first is the other's primary, so that chains of primaries end
void test_binary_primaries() {
    // A planet around a binary is out of the nearer star's sphere: it orbits both
    const std::vector<double> mass = {1e30, 1e30, 1e20};
    const std::vector<Vec> pos = {{}, {1e11, 0.0, 0.0}, {5e11, 0.0, 0.0}}, vel(3);
    const std::vector<uint32_t> named = {0, 1, 2};
    const auto primaries = Orbit::find_primaries(named, mass.data(), pos.data());
    CHECK(primaries == std::vector<int32_t>({-1, 0, 0}));
    const auto attractor = Orbit::find_attractor({1e20, 2, pos[2], {}}, named, primaries,
            mass.data(), pos.data(), vel.data(), mask(3, {2}));
    CHECK(attractor && attractor->primary == 0 && attractor->inner_count == 1);
    CHECK(attractor && (attractor->pos - Vec(5e10, 0.0, 0.0)).length() <= 1e-15 * 5e10);
    // The stars orbit each other
    const auto first = Orbit::find_attractor({1e30, 0, pos[0], {}}, named, primaries, mass.data(),
            pos.data(), vel.data(), mask(3, {0}));
    CHECK(first && first->primary == 1 && first->inner_count == 0);
    const auto second = Orbit::find_attractor({1e30, 1, pos[1], {}}, named, primaries,
            mass.data(), pos.data(), vel.data(), mask(3, {1}));
    CHECK(second && second->primary == 0 && second->inner_count == 0);
    // It orbits the pair, so it isn't a satellite of either star
    CHECK(Orbit::find_satellites(0, named, primaries, mass.data(), pos.data()).empty());
    CHECK(Orbit::find_satellites(1, named, primaries, mass.data(), pos.data()).empty());
    // Unlike a planet close to one star of a wide pair
    const std::vector<Vec> wide = {{}, {1e13, 0.0, 0.0}, {1e13 + 1.5e11, 0.0, 0.0}};
    const auto wide_primaries = Orbit::find_primaries(named, mass.data(), wide.data());
    CHECK(Orbit::find_satellites(1, named, wide_primaries, mass.data(), wide.data())
            == std::vector<uint32_t>({2}));
    CHECK(Orbit::find_satellites(0, named, wide_primaries, mass.data(), wide.data()).empty());

    // A planet around a star far from a binary, and one beyond the binary, which orbits the star
    // and the binary's both stars
    const std::vector<double> mass2 = {1e31, 1e30, 1e30, 1e24, 0.0};
    const std::vector<Vec> pos2 = {{}, {1e13, 0.0, 0.0}, {1e13 + 1e11, 0.0, 0.0},
            {-3e13, 0.0, 0.0}, {1e11, 0.0, 0.0}};
    const std::vector<Vec> vel2(5);
    const std::vector<uint32_t> named2 = {0, 1, 2, 3, 4};
    const auto primaries2 = Orbit::find_primaries(named2, mass2.data(), pos2.data());
    CHECK(primaries2 == std::vector<int32_t>({-1, 0, 1, 0, 0}));
    const auto attractor2 = Orbit::find_attractor({0.0, 4, pos2[4], {}}, named2, primaries2,
            mass2.data(), pos2.data(), vel2.data(), mask(5, {4}));
    CHECK(attractor2 && attractor2->primary == 0 && attractor2->inner_count == 0);
    const auto outer = Orbit::find_attractor({1e24, 3, pos2[3], {}}, named2, primaries2,
            mass2.data(), pos2.data(), vel2.data(), mask(5, {3}));
    // The binary's stars, and the massless body near the star
    CHECK(outer && outer->primary == 0 && outer->inner_count == 3);
    CHECK(outer && std::abs(outer->mass / 1.2e31 - 1.0) <= 1e-15);
}

// A star with a planet orbits its equal twin: its primary is as heavy as the star, not the pair
void test_twin_with_planet() {
    const double G = Constants::Simulation::G, separation = 1e12, close = 1e10;
    const std::vector<double> mass = {1e30, 1e30, 1e25};
    const double binary_speed = std::sqrt(G * 2e30 / separation);
    const std::vector<Vec> pos = {{}, {separation, 0.0, 0.0}, {separation + close, 0.0, 0.0}};
    const std::vector<Vec> vel = {{0.0, -binary_speed / 2.0, 0.0}, {0.0, binary_speed / 2.0, 0.0},
            {0.0, binary_speed / 2.0 + std::sqrt(G * 1e30 / close), 0.0}};
    const std::vector<uint32_t> named = {0, 1, 2};
    const auto primaries = Orbit::find_primaries(named, mass.data(), pos.data());
    CHECK(primaries == std::vector<int32_t>({-1, 0, 1}));
    CHECK(Orbit::find_satellites(1, named, primaries, mass.data(), pos.data())
            == std::vector<uint32_t>({2}));
    CHECK(Orbit::find_satellites(0, named, primaries, mass.data(), pos.data()).empty());

    const auto star = Orbit::body_orbit(1, 1, named, primaries, mass.data(), pos.data(),
            vel.data());
    CHECK(star && star->attractor.primary == 0 && star->satellite_count == 1);
    // The planet, 1e-5 of the target's mass, moves its velocity by 1 m/s
    CHECK(star && star->elements.closed() && star->elements.eccentricity < 1e-3);
    // The other star orbits it, merged with the planet inside its orbit
    const auto twin = Orbit::body_orbit(0, 0, named, primaries, mass.data(), pos.data(),
            vel.data());
    CHECK(twin && twin->attractor.primary == 1 && twin->attractor.inner_count == 1);
    CHECK(twin && twin->satellite_count == 0 && twin->elements.closed());
    // The planet orbits its star
    const auto planet = Orbit::body_orbit(2, 2, named, primaries, mass.data(), pos.data(),
            vel.data());
    CHECK(planet && planet->attractor.primary == 1 && planet->elements.eccentricity < 1e-3);
}

// Twin moons orbiting each other around a planet are both its satellites
void test_twin_moons() {
    const std::vector<double> mass = {2e30, 1e25, 1e20, 1e20};
    const std::vector<Vec> pos = {{}, {1e11, 0.0, 0.0}, {1e11 + 1e8, 0.0, 0.0},
            {1e11 + 1e8 + 1e5, 0.0, 0.0}};
    const std::vector<uint32_t> named = {0, 1, 2, 3};
    const auto primaries = Orbit::find_primaries(named, mass.data(), pos.data());
    CHECK(primaries == std::vector<int32_t>({-1, 0, 1, 2}));
    CHECK(Orbit::find_satellites(1, named, primaries, mass.data(), pos.data())
            == std::vector<uint32_t>({2, 3}));
    CHECK(Orbit::find_satellites(2, named, primaries, mass.data(), pos.data()).empty());
}

// A planet around a binary star stays with both stars as it passes the lighter one, unlike a moon
// of that star
void test_sphere_of_influence() {
    // Kepler-16-like: stars A and B, a planet beyond B and a moon of B
    const std::vector<double> mass = {1.37e30, 4e29, 6.3e26, 1e22};
    const std::vector<Vec> pos = {{}, {3.4e10, 0.0, 0.0}, {9e10, 0.0, 0.0}, {3.5e10, 0.0, 0.0}},
                           vel(4);
    const std::vector<uint32_t> named = {0, 1, 2, 3};
    // By m / d^3, B is the planet's primary, but the planet is far out of B's sphere
    CHECK(Orbit::find_primary(mass[2], pos[2], named, mass.data(), pos.data(), mask(4, {2}))
            == 1u);
    const auto primaries = Orbit::find_primaries(named, mass.data(), pos.data());
    CHECK(primaries == std::vector<int32_t>({-1, 0, 0, 1}));
    const auto planet = Orbit::find_attractor({mass[2], 2, pos[2], {}}, named, primaries,
            mass.data(), pos.data(), vel.data(), mask(4, {2}));
    CHECK(planet && planet->primary == 0 && planet->inner_count == 2);
    const auto moon = Orbit::find_attractor({mass[3], 3, pos[3], {}}, named, primaries,
            mass.data(), pos.data(), vel.data(), mask(4, {3}));
    CHECK(moon && moon->primary == 1 && moon->inner_count == 0);
}

// A planet in the x-y plane with moons on inclined orbits, one over the planet's pole: primaries,
// satellites and attractors work on 3D distances, the moons' orbits come out around their planet,
// oriented to the x-y plane, and the one going round the other way than the planet goes round
// the Sun is retrograde
void test_inclined_hierarchy() {
    const double sun = 2e30, planet = 1.9e27, a = 7.8e11;
    const double moon_mu = G * planet;  // the moons are too light to matter
    struct Moon {
        double mass, p, e, node, inclination, argument, nu;
    };
    // Prograde, retrograde like Triton, and polar, at its pole: argument + anomaly = 90 degrees
    const std::vector<Moon> moons = {{3e15, 6e8, 0.01, 0.7, 0.5, 0.3, 1.0},
            {2e15, 9e8, 0.03, 3.5, 157.0 * PI / 180.0, 1.4, 2.0},
            {1e15, 3e8, 0.02, 0.2, PI / 2.0, 0.5, PI / 2.0 - 0.5}};
    std::vector<double> mass = {sun, planet};
    std::vector<Vec> pos = {{}, {a, 0.0, 0.0}};
    std::vector<Vec> vel = {{}, {0.0, std::sqrt(G * (sun + planet) / a), 0.0}};
    for (const Moon& moon : moons) {
        const auto [moon_pos, moon_vel] = state_at(moon.e, moon.p, moon.nu,
                orientation(moon.node, moon.inclination, moon.argument), moon_mu);
        mass.push_back(moon.mass);
        pos.push_back(pos[1] + moon_pos);
        vel.push_back(vel[1] + moon_vel);
    }
    CHECK_NEAR((pos[4] - pos[1]).x, 0.0, 1e-6 * moons[2].p);  // over the pole
    CHECK_NEAR((pos[4] - pos[1]).y, 0.0, 1e-6 * moons[2].p);
    const std::vector<uint32_t> named = {0, 1, 2, 3, 4};
    const auto primaries = Orbit::find_primaries(named, mass.data(), pos.data());
    CHECK(primaries == std::vector<int32_t>({-1, 0, 1, 1, 1}));
    CHECK(Orbit::find_satellites(1, named, primaries, mass.data(), pos.data())
            == std::vector<uint32_t>({2, 3, 4}));
    for (uint32_t i = 0; i < moons.size(); i++) {
        const Moon& moon = moons[i];
        const auto orbit = Orbit::body_orbit(2 + i, 2 + i, named, primaries, mass.data(),
                pos.data(), vel.data());
        CHECK(orbit && orbit->attractor.primary == 1);
        if (!orbit) {
            continue;
        }
        const Orbit::Elements& el = orbit->elements;
        // The inner moons are merged with the planet, and so are their tiny masses
        CHECK_REL(el.semi_latus_rectum, moon.p, 1e-9);
        CHECK_NEAR(el.eccentricity, moon.e, 1e-9);
        CHECK_NEAR(el.inclination, moon.inclination, 1e-9);
        CHECK(el.ascending_node && el.argument_of_periapsis);
        if (el.ascending_node && el.argument_of_periapsis) {
            CHECK_NEAR(angle_between(*el.ascending_node, moon.node), 0.0, 1e-9);
            CHECK_NEAR(angle_between(*el.argument_of_periapsis, moon.argument), 0.0, 1e-9);
        }
    }
    const auto retrograde = [&](uint32_t i) {
        const auto orbit = Orbit::body_orbit(i, i, named, primaries, mass.data(), pos.data(),
                vel.data());
        return orbit && orbit->retrograde;
    };
    CHECK(!retrograde(2) && retrograde(3));
    // The planet with its satellites, around the Sun: in the x-y plane, prograde
    const auto planet_orbit =
            Orbit::body_orbit(1, 1, named, primaries, mass.data(), pos.data(), vel.data());
    CHECK(planet_orbit && planet_orbit->satellite_count == 3 && !planet_orbit->retrograde);
    CHECK(planet_orbit && planet_orbit->elements.inclination < 1e-9);
    // Around the Sun, which has no primary, retrograde means against +z
    std::vector<Vec> reversed = vel;
    reversed[1] = -vel[1];
    const auto against = Orbit::body_orbit(1, 1, named, primaries, mass.data(), pos.data(),
            reversed.data());
    CHECK(against && against->retrograde && std::abs(against->elements.inclination - PI) < 1e-9);
}

// A planet in the x-y plane tipped over by 98 degrees like Uranus, with moons in its equator,
// against its spin and nearly over its poles: with the planet's pole their inclinations are to
// its equator as they were placed, and those going round with its spin are prograde, although
// they go round the other way than the planet goes round the Sun, which they are without it.
// Bodies whose primary has no pole get no equator, and a star's pole gives its planets one.
void test_poles() {
    const double sun = 2e30, planet = 8.7e25, a = 2.9e12;
    const Rotation equator = orientation(0.0, 98.0 * DEG, 0.0);  // to the planet's equator
    const Vec pole = equator({0.0, 0.0, 1.0});
    struct Moon {
        double inclination, node, argument;  // to the planet's equator
    };
    const std::vector<Moon> moons = {{0.3 * DEG, 0.4, 1.0}, {157.0 * DEG, 2.0, 0.5},
            {89.0 * DEG, 4.0, 2.5}};
    std::vector<double> mass = {sun, planet};
    std::vector<Vec> pos = {{}, {a, 0.0, 0.0}};
    std::vector<Vec> vel = {{}, {0.0, std::sqrt(G * (sun + planet) / a), 0.0}};
    for (const Moon& moon : moons) {
        const Rotation in_equator = orientation(moon.node, moon.inclination, moon.argument);
        const auto [moon_pos, moon_vel] = state_at(0.01, 2e8 * static_cast<double>(pos.size()),
                1.0, {equator(in_equator.x), equator(in_equator.y), equator(in_equator.z)},
                G * planet);
        mass.push_back(1e15);  // too light to matter
        pos.push_back(pos[1] + moon_pos);
        vel.push_back(vel[1] + moon_vel);
    }
    const std::vector<uint32_t> named = {0, 1, 2, 3, 4};
    const auto primaries = Orbit::find_primaries(named, mass.data(), pos.data());
    CHECK(primaries == std::vector<int32_t>({-1, 0, 1, 1, 1}));
    const auto orbit = [&](uint32_t i, std::span<const Vec> poles) {
        return Orbit::body_orbit(i, i, named, primaries, mass.data(), pos.data(), vel.data(),
                poles);
    };
    const auto equatorial = orbit(2, {});
    CHECK(equatorial && equatorial->retrograde && !equatorial->equator_inclination);
    const std::vector<Vec> poles = {{}, pole, {}, {}, {}};
    for (uint32_t i = 0; i < moons.size(); i++) {
        const auto moon = orbit(2 + i, poles);
        CHECK(moon && moon->equator_inclination);
        if (!moon || !moon->equator_inclination) {
            continue;
        }
        CHECK_NEAR(*moon->equator_inclination, moons[i].inclination, 1e-9);
        CHECK(moon->retrograde == (moons[i].inclination > PI / 2.0));
        CHECK(Orbit::retrograde(moon->elements.angular_momentum, moon->attractor, named,
                      primaries, pos.data(), vel.data(), poles)
                == moon->retrograde);
    }
    // Around the Sun, which has no pole: against +z, and no equator
    const auto planet_orbit = orbit(1, poles);
    CHECK(planet_orbit && !planet_orbit->retrograde && !planet_orbit->equator_inclination);
    // With the Sun's pole 7 degrees from +z
    const std::vector<Vec> with_sun = {orientation(1.0, 7.0 * DEG, 0.0)({0.0, 0.0, 1.0}), pole, {},
            {}, {}};
    const auto tilted = orbit(1, with_sun);
    CHECK(tilted && !tilted->retrograde && tilted->equator_inclination);
    CHECK(tilted && tilted->equator_inclination
            && std::abs(*tilted->equator_inclination - 7.0 * DEG) < 1e-9);
    // Along, against and across the pole
    CHECK(Orbit::equator_inclination({0.0, 0.0, 2.0}, {0.0, 0.0, 1.0}) == 0.0);
    CHECK_NEAR(Orbit::equator_inclination({0.0, 0.0, -2.0}, {0.0, 0.0, 1.0}), PI, 1e-15);
    CHECK_NEAR(Orbit::equator_inclination({3.0, 0.0, 0.0}, {0.0, 0.0, 1.0}), PI / 2.0, 1e-15);
}

// The orbit of the tracing tests: e = 0.5, q = 1e11 around the origin
constexpr double MARGIN_PX = 2.0, TOLERANCE_PX = 0.5;

Orbit::Elements ellipse() {
    const double q = 1e11, e = 0.5;
    return elements({q, 0.0, 0.0}, {0.0, std::sqrt(MU * (1.0 + e) / q), 0.0});
}

bool in_grown_window(sf::Vector2f p) {
    return p.x >= -MARGIN_PX - 1e-3 && p.x <= WINDOW.x + MARGIN_PX + 1e-3
           && p.y >= -MARGIN_PX - 1e-3 && p.y <= WINDOW.y + MARGIN_PX + 1e-3;
}

std::vector<Orbit::Segment> trace(const Orbit::Elements& el, const Projection& projection,
        Vec focus = {}) {
    std::vector<Orbit::Segment> segments;
    Orbit::trace(el, focus, projection, WINDOW, segments, TOLERANCE_PX, MARGIN_PX);
    return segments;
}

// The top view of the ellipse's centre, at (-a e, 0), in the middle of the window
Projection ellipse_view(double ppm) {
    return top_view(Vec(-1e11, 0.0, 0.0) - Vec(WINDOW.x, WINDOW.y, 0.0) / 2.0 / ppm, ppm);
}

void test_trace_visible() {
    const Orbit::Elements el = ellipse();
    const double ppm = 2e-9;
    const Projection projection = ellipse_view(ppm);
    const auto segments = trace(el, projection);
    CHECK(!segments.empty() && segments.size() < 2000);

    double length = 0.0, worst_error = 0.0;
    for (const auto& segment : segments) {
        length += (segment.b - segment.a).length();
        for (const sf::Vector2f end : {segment.a, segment.b}) {
            CHECK(in_grown_window(end));
            const Vec world = projection.eye + Vec(end.x, end.y, 0.0) / ppm;
            const double phi = std::atan2(world.y, world.x);
            const double r = el.semi_latus_rectum
                             / (1.0 + el.eccentricity * std::cos(phi - angle_of(el.perifocal_p)));
            worst_error = std::max(worst_error, std::abs(world.length() - r) * ppm);
        }
    }
    CHECK(worst_error <= 1.0);
    // Ramanujan's perimeter
    const double a = el.semi_major_axis, b = a * std::sqrt(1.0 - el.eccentricity * el.eccentricity);
    const double perimeter = PI * (3.0 * (a + b) - std::sqrt((3.0 * a + b) * (a + 3.0 * b)));
    CHECK_REL(length, perimeter * ppm, 0.01);
    // In order along the orbit, starting at its periapsis, and how far along it they are: in the
    // top view of an orbit in the x-y plane, as far as their chords say
    const Vec start = projection.to_window(el.position_at(0.0));
    CHECK_NEAR((Point(segments.front().a) - Point(start.x, start.y)).length(), 0.0, 1e-3);
    CHECK(segments.front().arc_a_px == 0.0);
    for (size_t i = 0; i < segments.size(); i++) {
        const Orbit::Segment& segment = segments[i];
        const double chord_px = (segment.b - segment.a).length();
        CHECK(segment.arc_b_px - segment.arc_a_px >= chord_px - 1e-3);
        CHECK(segment.arc_b_px - segment.arc_a_px <= chord_px + 0.1);
        CHECK(segment.depth_ratio == 1.0);
        if (i > 0) {
            CHECK_NEAR((segment.a - segments[i - 1].b).length(), 0.0, 1e-3);
            CHECK(segment.arc_a_px == segments[i - 1].arc_b_px);
        }
    }
    // The arcs' lengths add up to the perimeter
    CHECK_NEAR(segments.back().arc_b_px, Orbit::arc_length(el, 2.0 * PI) * ppm, 1e-3);
}

void test_trace_deep_zoom() {
    const Orbit::Elements el = ellipse();
    const double ppm = 1.0;  // 1 m per pixel
    const Vec half_window = Vec(WINDOW.x, WINDOW.y, 0.0) / 2.0;
    const Projection projection = top_view(el.position_at(1.0) - half_window / ppm, ppm);
    const auto segments = trace(el, projection);
    CHECK(!segments.empty() && segments.size() < 200);

    double nearest = INF;
    const sf::Vector2f centre = WINDOW / 2.f;
    for (const auto& segment : segments) {
        CHECK(in_grown_window(segment.a) && in_grown_window(segment.b));
        const sf::Vector2f d = segment.b - segment.a;
        const float t = std::clamp((centre - segment.a).dot(d) / d.lengthSquared(), 0.f, 1.f);
        nearest = std::min(nearest, static_cast<double>((segment.a + t * d - centre).length()));
    }
    CHECK(nearest <= 1.0);

    // Too far along the orbit in pixels (1e15) to place dashes precisely: they are placed from
    // where the chord through the window starts
    const double deep = 1e4;
    const auto deeper = trace(el, top_view(el.position_at(1.0) - half_window / deep, deep));
    CHECK(!deeper.empty());
    for (const auto& segment : deeper) {
        CHECK(segment.arc_a_px >= 0.0 && segment.arc_b_px < 1e9);
    }
}

void test_trace_off_screen() {
    CHECK(trace(ellipse(), top_view({1e13, 1e13, 0.0}, 2e-9)).empty());
    // A window inside a large orbit's ring, around its focus, and one the ring crosses
    const double r = 1e12;
    const Orbit::Elements circle = elements({r, 0.0, 0.0}, {0.0, std::sqrt(MU / r), 0.0});
    const double ppm = 2e-9;  // the window spans 8e11 x 4.5e11 m
    const Vec half_window = Vec(WINDOW.x, WINDOW.y, 0.0) / 2.0;
    CHECK(trace(circle, top_view(-half_window / ppm, ppm)).empty());
    CHECK(!trace(circle, top_view(Vec(r, 0.0, 0.0) - half_window / ppm, ppm)).empty());
}

void test_trace_open() {
    const double e = 1.5, q = 1e11;
    const Orbit::Elements el = elements({q, 0.0, 0.0}, {0.0, std::sqrt(MU * (1.0 + e) / q), 0.0});
    const double ppm = 2e-9;
    const auto segments = trace(el, top_view(-Vec(WINDOW.x, WINDOW.y, 0.0) / 2.0 / ppm, ppm));
    CHECK(!segments.empty());
    for (const auto& segment : segments) {
        CHECK(std::isfinite(segment.a.x) && std::isfinite(segment.a.y)
                && std::isfinite(segment.b.x) && std::isfinite(segment.b.y));
        CHECK(in_grown_window(segment.a) && in_grown_window(segment.b));
    }
}

void test_dashes() {
    const std::vector<Orbit::Segment> segments = {{{10.f, 20.f}, {110.f, 20.f}, 0.0, 100.0}};
    sf::VertexArray lines(sf::PrimitiveType::Lines);
    Orbit::append_dashes(segments, 8.f, 6.f, sf::Color::Red, lines);
    CHECK(lines.getVertexCount() == 16);
    if (lines.getVertexCount() == 16) {
        CHECK(lines[0].position == sf::Vector2f(10.f, 20.f));
        for (size_t dash = 0; dash < 8; dash++) {
            const float length = (lines[2 * dash + 1].position - lines[2 * dash].position).length();
            CHECK_NEAR(length, dash < 7 ? 8.0 : 2.0, 1e-4);
            CHECK_NEAR(lines[2 * dash].position.x, 10.0 + 14.0 * dash, 1e-4);
        }
        CHECK(lines[0].color == sf::Color::Red);
    }

    // Dashes end and start where the segments' lengths along the orbit say
    const auto dashes = [](std::vector<Orbit::Segment> segments) {
        sf::VertexArray lines(sf::PrimitiveType::Lines);
        Orbit::append_dashes(segments, 8.f, 6.f, sf::Color::Red, lines);
        std::vector<float> xs;
        for (size_t i = 0; i < lines.getVertexCount(); i++) {
            xs.push_back(lines[i].position.x);
        }
        return xs;
    };
    using Xs = std::vector<float>;
    // Across segments that meet: dashes 0..5 and 5..8, a gap to 14, then 14..20
    CHECK(dashes({{{0.f, 0.f}, {5.f, 0.f}, 0.0, 5.0}, {{5.f, 0.f}, {10.f, 0.f}, 5.0, 10.0},
                  {{10.f, 0.f}, {20.f, 0.f}, 10.0, 20.0}})
            == Xs({0.f, 5.f, 5.f, 8.f, 14.f, 20.f}));
    // 3 px into a dash, and 3 px before one
    CHECK(dashes({{{0.f, 0.f}, {20.f, 0.f}, 3.0, 23.0}}) == Xs({0.f, 5.f, 11.f, 19.f}));
    CHECK(dashes({{{0.f, 0.f}, {20.f, 0.f}, -3.0, 17.0}}) == Xs({3.f, 11.f, 17.f, 20.f}));
    // After a jump along the orbit: 100 px is 2 px into a dash
    CHECK(dashes({{{0.f, 0.f}, {10.f, 0.f}, 0.0, 10.0}, {{30.f, 0.f}, {40.f, 0.f}, 100.0, 110.0}})
            == Xs({0.f, 8.f, 30.f, 36.f}));
    // A segment foreshortened to 20 px of 28 px along the orbit: dashes 0..8 and 14..22 of it
    const Xs foreshortened = dashes({{{0.f, 0.f}, {20.f, 0.f}, 0.0, 28.0}});
    CHECK(foreshortened.size() == 4);
    if (foreshortened.size() == 4) {
        const float expected[] = {0.f, 160.f / 28.f, 280.f / 28.f, 440.f / 28.f};
        for (size_t i = 0; i < 4; i++) {
            CHECK_NEAR(foreshortened[i], expected[i], 1e-5);
        }
    }
    // 1.25 times as deep at its end: of 28 px along the orbit, f is 1.25 f / (1 + 0.25 f) of the
    // way on screen
    const Xs deeper = dashes({{{0.f, 0.f}, {20.f, 0.f}, 0.0, 28.0, 1.25}});
    CHECK(deeper.size() == 4);
    if (deeper.size() == 4) {
        const auto on_screen = [](float f) { return 20.f * 1.25f * f / (1.f + 0.25f * f); };
        const float expected[] = {0.f, on_screen(8.f / 28.f), on_screen(14.f / 28.f),
                on_screen(22.f / 28.f)};
        for (size_t i = 0; i < 4; i++) {
            CHECK_NEAR(deeper[i], expected[i], 1e-5);
        }
    }
    // Squeezed 2.8 times: the pattern twice as long, dashes 0..16 and 28..44 of 56 px along the
    // orbit; 4 times as deep at its end too, squeezed 11.2 times there: 8 times as long, 0..64
    const Xs squeezed = dashes({{{0.f, 0.f}, {20.f, 0.f}, 0.0, 56.0}});
    CHECK(squeezed.size() == 4);
    if (squeezed.size() == 4) {
        const float expected[] = {0.f, 20.f * 16.f / 56.f, 10.f, 20.f * 44.f / 56.f};
        for (size_t i = 0; i < 4; i++) {
            CHECK_NEAR(squeezed[i], expected[i], 1e-5);
        }
    }
    CHECK(dashes({{{0.f, 0.f}, {20.f, 0.f}, 0.0, 56.0, 4.0}}) == Xs({0.f, 20.f}));
    // 14 2^40 px along the orbit seen in 7 px, squeezed 2^42 times: a pattern 2^42 times as long,
    // one of whose dashes starts in the segment's middle, 5 of its periods along the orbit
    const double unit = std::ldexp(1.0, 40);
    CHECK(dashes({{{0.f, 0.f}, {7.f, 0.f}, 273.0 * unit, 287.0 * unit}}) == Xs({3.5f, 7.f}));
    // A segment along no length of the orbit, or of none on screen, draws nothing
    CHECK(dashes({{{5.f, 5.f}, {6.f, 5.f}, 3.0, 3.0}}).empty());
    CHECK(dashes({{{5.f, 5.f}, {5.f, 5.f}, 3.0, 9.0}}).empty());

    // The dashes' ends carry their depths' codes, which vary linearly on screen between the
    // segment's ends': in perspective a scale over the depth, from 2 m to 2.5 m deep; in
    // orthographic the depth behind a plane times a scale; without a scale, 0
    const auto codes = [](const Orbit::DepthCode& depth) {
        const std::vector<Orbit::Segment> deepening = {
                {{0.f, 0.f}, {20.f, 0.f}, 0.0, 28.0, 1.25, 2.0, 2.5}};
        sf::VertexArray lines(sf::PrimitiveType::Lines);
        Orbit::append_dashes(deepening, 8.f, 6.f, sf::Color::Red, lines, depth);
        std::vector<std::pair<float, float>> codes;  // where on screen, the code
        for (size_t i = 0; i < lines.getVertexCount(); i++) {
            CHECK(lines[i].texCoords.y == 0.f);
            codes.emplace_back(lines[i].position.x / 20.f, lines[i].texCoords.x);
        }
        return codes;
    };
    const auto perspective = codes({.perspective = true, .scale = 10.0});
    CHECK(perspective.size() == 4);
    for (const auto& [on_screen, code] : perspective) {
        CHECK_NEAR(code, 5.0 + (4.0 - 5.0) * on_screen, 1e-5);
    }
    // The first dash's end, 8 of 28 px along the orbit: (2 + 0.5 * 8 / 28) m deep
    CHECK(perspective.size() == 4 && std::abs(perspective[1].second - 10.0 / (2.0 + 4.0 / 28.0))
                                             < 1e-5);
    const auto orthographic = codes({.perspective = false, .scale = 0.5, .front_m = 1.0});
    CHECK(orthographic.size() == 4);
    for (const auto& [on_screen, code] : orthographic) {
        CHECK_NEAR(code, 0.5 + (0.75 - 0.5) * on_screen, 1e-5);
    }
    for (const auto& [on_screen, code] : codes({})) {
        CHECK(code == 0.f);
    }
}

// Chasing a body along its orbit from 100 km behind it, the orbit is billions of the target's
// pixels long, squeezed on screen: in perspective its far side, in orthographic the stretch
// running away from the eye. Its segments have at most two dashes per period of their length on
// screen, far fewer than the target's pixels would give.
void test_dashes_bounded() {
    using namespace Constants::Graphics;
    const double period = static_cast<double>(ORBIT_DASH_PX) + ORBIT_GAP_PX;
    const Orbit::Elements el = ellipse();
    const double nu = 2.5, elevation = 0.1 * PI / 180.0;
    const Vec target = el.position_at(nu);
    const Vec ahead = el.position_at(nu + 1e-6) - target;
    const Vec back = -std::cos(elevation) * ahead / ahead.length()
                     + std::sin(elevation) * Vec(0.0, 0.0, 1.0);
    for (const Projection::Kind kind : {Projection::Kind::PERSPECTIVE,
                 Projection::Kind::ORTHOGRAPHIC}) {
        const Projection projection =
                camera_view(kind, target, 1e5, std::atan2(back.y, back.x), std::asin(back.z));
        const auto segments = trace(el, projection);
        sf::VertexArray lines(sf::PrimitiveType::Lines);
        Orbit::append_dashes(segments, ORBIT_DASH_PX, ORBIT_GAP_PX, sf::Color::White, lines);
        double bound = 0.0, unbounded = 0.0;
        for (const Orbit::Segment& segment : segments) {
            bound += 2.0 * (segment.b - segment.a).length() / period + 1.0;
            unbounded += (segment.arc_b_px - segment.arc_a_px) / period;
        }
        const size_t count = lines.getVertexCount() / 2;
        CHECK(count > 0 && count <= bound && 100.0 * count < unbounded);
        if (!(count > 0 && count <= bound && 100.0 * count < unbounded)) {
            fmt::println("  {} dashes, at most {}, {} at the reference scale", count, bound,
                    unbounded);
        }
    }
}

// Dashes keep their places on an orbit as the view moves along it, as when it follows a body, and
// so do the longer dashes of an orbit squeezed 3 times on screen (a reference scale 3 times the
// scale), twice as long
void test_dashes_stay_put() {
    const Orbit::Elements el = ellipse();
    const double ppm = 1e-7;  // the orbit is 1e5 px around
    const Vec shift(400.0, 150.0, 0.0);
    std::vector<size_t> counts;
    for (const double squeeze : {1.0, 3.0}) {
        Projection view =
                top_view(el.position_at(1.0) - Vec(WINDOW.x, WINDOW.y, 0.0) / 2.0 / ppm, ppm);
        Projection moved = top_view(view.eye + shift / ppm, ppm);
        view.reference_scale = moved.reference_scale = squeeze * ppm;
        sf::VertexArray dashes(sf::PrimitiveType::Lines), moved_dashes(sf::PrimitiveType::Lines);
        Orbit::append_dashes(trace(el, view), 8.f, 6.f, sf::Color::White, dashes);
        Orbit::append_dashes(trace(el, moved), 8.f, 6.f, sf::Color::White, moved_dashes);
        const auto well_inside = [](sf::Vector2f p) {
            return p.x > 40.f && p.x < WINDOW.x - 40.f && p.y > 40.f && p.y < WINDOW.y - 40.f;
        };
        size_t compared = 0, matched = 0;
        for (size_t i = 0; i < dashes.getVertexCount(); i++) {
            const sf::Vector2f end = dashes[i].position;
            const sf::Vector2f moved_end = end - sf::Vector2f(shift.x, shift.y);
            if (!well_inside(end) || !well_inside(moved_end)) {
                continue;
            }
            compared++;
            float nearest = INF;
            for (size_t j = 0; j < moved_dashes.getVertexCount(); j++) {
                nearest = std::min(nearest, (moved_dashes[j].position - moved_end).length());
            }
            matched += nearest < 0.05f;
        }
        CHECK(compared > 20 && matched == compared);
        counts.push_back(dashes.getVertexCount());
    }
    // 3 times as many periods along the orbit, each twice as long
    CHECK(counts.size() == 2 && std::abs(2.0 * counts[1] / (3.0 * counts[0]) - 1.0) < 0.01);
}

// The distance from a window point to a segment
double distance_to(Point point, const Orbit::Segment& segment) {
    const Point a(segment.a), d = Point(segment.b) - a;
    const double length_squared = d.lengthSquared();
    const double t =
            length_squared > 0.0 ? std::clamp((point - a).dot(d) / length_squared, 0.0, 1.0) : 0.0;
    return (a + t * d - point).length();
}

// The window position of a world position
Point window_of(const Projection& projection, Vec world) {
    const Vec window = projection.to_window(world);
    return {window.x, window.y};
}

// The true anomaly of the point `length` along a closed orbit from its periapsis
double anomaly_at_length(const Orbit::Elements& el, double length) {
    double lo = 0.0, hi = 2.0 * PI;
    for (int i = 0; i < 56; i++) {
        const double mid = 0.5 * (lo + hi);
        (Orbit::arc_length(el, mid) < length ? lo : hi) = mid;
    }
    return 0.5 * (lo + hi);
}

// The window position of the point `length_px` along an orbit from its periapsis, in pixels at
// the projection's reference scale
Point window_at_length(const Orbit::Elements& el, Vec focus, const Projection& projection,
        double length_px) {
    return window_of(projection,
            focus + el.position_at(anomaly_at_length(el, length_px / projection.reference_scale)));
}

// How well segments traced through `projection` follow a closed orbit around `focus`
struct TraceErrors {
    bool in_window = true;     // every end finite and in the window grown by the margin
    bool in_front = true;      // every end as far along the orbit as a point in front of the eye
    double arc_px = 0.0;       // the farthest end from the orbit's point as far along it
    double middle_px = 0.0;    // the farthest midpoint on screen from the orbit's point there
    double coverage_px = 0.0;  // the farthest visible point of the orbit from the segments
    size_t covered = 0;        // visible points looked at
    double depth = 0.0;        // the largest relative error of the depths: an end's, and halfway
                               // on screen
};

// The orbit's visible points are `samples` points between true anomalies nu0 and nu1, in front of
// the near plane and in the window shrunk by a pixel. A segment's midpoint on screen is as far
// along the orbit as its depth ratio says: f = 1 / (1 + r), and as deep as its ends' depths say:
// in perspective the inverse depth varies linearly on screen, in orthographic the depth.
TraceErrors trace_errors(const Orbit::Elements& el, Vec focus, const Projection& projection,
        const std::vector<Orbit::Segment>& segments, double nu0, double nu1, int samples) {
    TraceErrors errors;
    for (const Orbit::Segment& segment : segments) {
        for (const auto& [end, arc_px] :
                {std::pair(segment.a, segment.arc_a_px), std::pair(segment.b, segment.arc_b_px)}) {
            errors.in_window = errors.in_window && in_grown_window(end);
            const double length = arc_px / projection.reference_scale;
            errors.in_front = errors.in_front
                              && projection.in_front(
                                      focus + el.position_at(anomaly_at_length(el, length)));
            errors.arc_px = std::max(errors.arc_px,
                    (window_at_length(el, focus, projection, arc_px) - Point(end)).length());
        }
        const double middle_arc_px = segment.arc_a_px
                                     + (segment.arc_b_px - segment.arc_a_px)
                                               / (1.0 + segment.depth_ratio);
        const Point middle = 0.5 * (Point(segment.a) + Point(segment.b));
        errors.middle_px = std::max(errors.middle_px,
                (window_at_length(el, focus, projection, middle_arc_px) - middle).length());
        const auto depth_at = [&](double arc_px) {
            const double length = arc_px / projection.reference_scale;
            return projection.to_camera(focus + el.position_at(anomaly_at_length(el, length))).z;
        };
        const double za = segment.depth_a_m, zb = segment.depth_b_m;
        const double halfway = projection.kind == Projection::Kind::PERSPECTIVE
                                       ? 2.0 / (1.0 / za + 1.0 / zb)
                                       : 0.5 * (za + zb);
        for (const auto& [depth, arc_px] : {std::pair(za, segment.arc_a_px),
                     std::pair(zb, segment.arc_b_px), std::pair(halfway, middle_arc_px)}) {
            const double expected = depth_at(arc_px);
            errors.depth = std::max(errors.depth, std::abs(depth - expected) / std::abs(expected));
        }
    }
    for (int k = 0; k <= samples; k++) {
        const Vec world = focus + el.position_at(nu0 + (nu1 - nu0) * k / samples);
        const Point window = window_of(projection, world);
        if (!projection.in_front(world) || window.x < 1.0 || window.y < 1.0
                || window.x > WINDOW.x - 1.0 || window.y > WINDOW.y - 1.0) {
            continue;
        }
        double nearest = INF;
        for (const Orbit::Segment& segment : segments) {
            nearest = std::min(nearest, distance_to(window, segment));
        }
        errors.coverage_px = std::max(errors.coverage_px, nearest);
        errors.covered++;
    }
    return errors;
}

// The checks of a traced orbit's errors: chords within the tolerance of the orbit, and of where
// their lengths along it say, give or take a little, and every visible point drawn
void check_errors(const TraceErrors& errors, size_t min_covered) {
    constexpr double ERROR_PX = TOLERANCE_PX + 0.1;
    CHECK(errors.in_window && errors.in_front);
    CHECK(errors.arc_px <= ERROR_PX && errors.middle_px <= ERROR_PX);
    CHECK(errors.coverage_px <= ERROR_PX);
    CHECK(errors.covered >= min_covered);
    CHECK(errors.depth <= 5e-3);  // chords' depths, where the orbit passes close to the eye
    if (!(errors.arc_px <= ERROR_PX && errors.middle_px <= ERROR_PX
                && errors.coverage_px <= ERROR_PX)) {
        fmt::println("  ends {} px, midpoints {} px, coverage {} px", errors.arc_px,
                errors.middle_px, errors.coverage_px);
    }
}

// The ellipse seen at an angle, in perspective and orthographic, and turned around its centre
void test_trace_oblique() {
    const Orbit::Elements el = ellipse();
    const Vec centre(-1e11, 0.0, 0.0);
    using Kind = Projection::Kind;
    for (const Kind kind : {Kind::PERSPECTIVE, Kind::ORTHOGRAPHIC}) {
        for (const auto [yaw, pitch] : {std::pair(0.6, 0.7), std::pair(2.5, -0.3),
                     std::pair(-1.2, 1.4), std::pair(-PI / 2.0, PI / 2.0)}) {
            const Projection projection = camera_view(kind, centre, 7e11, yaw, pitch);
            const auto segments = trace(el, projection);
            CHECK(segments.size() > 50 && segments.size() < 4000);
            check_errors(trace_errors(el, {}, projection, segments, 0.0, 2.0 * PI, 4000), 3000);
            // One stretch around the orbit, from the periapsis, its length measured anew where it
            // spreads out on screen
            CHECK(segments.front().arc_a_px == 0.0);
            for (size_t i = 1; i < segments.size(); i++) {
                CHECK_NEAR(segments[i].arc_a_px, segments[i - 1].arc_b_px, 1e-3);
            }
        }
    }
}

// An orbit partly behind the camera, which is inside it: cut at the near plane
void test_trace_near_plane() {
    const Orbit::Elements el = ellipse();
    const Projection projection =
            camera_view(Projection::Kind::PERSPECTIVE, {}, 5e10, 0.0, 0.3);
    CHECK(!projection.in_front(el.position_at(0.0)) && projection.in_front(el.position_at(PI)));
    const auto segments = trace(el, projection);
    CHECK(!segments.empty() && segments.size() < 4000);
    check_errors(trace_errors(el, {}, projection, segments, 0.0, 2.0 * PI, 20000), 1000);
}

// Orbits wholly behind the camera have no segments
void test_trace_behind() {
    const Projection projection =
            camera_view(Projection::Kind::PERSPECTIVE, {}, 1e12, 0.0, 0.0);
    const double r = 1e9;
    const Orbit::Elements circle = elements({r, 0.0, 0.0}, {0.0, std::sqrt(MU / r), 0.0});
    CHECK(trace(circle, projection, {2e12, 0.0, 0.0}).empty());
    CHECK(trace(circle, projection, {1e12 + 1.5 * r, 0.0, 0.0}).empty());
    // Around the eye, beyond the near plane, it is seen
    const Orbit::Elements wide = elements({1e11, 0.0, 0.0}, {0.0, std::sqrt(MU / 1e11), 0.0});
    CHECK(!trace(wide, projection, {1e12, 0.0, 0.0}).empty());
}

// An orbit seen edge on, in perspective and orthographic: a line through the view axis
void test_trace_edge_on() {
    const Orbit::Elements el = ellipse();
    using Kind = Projection::Kind;
    for (const Kind kind : {Kind::PERSPECTIVE, Kind::ORTHOGRAPHIC}) {
        const Projection projection = camera_view(kind, {-1e11, 0.0, 0.0}, 7e11, 0.4, 0.0);
        const auto segments = trace(el, projection);
        CHECK(!segments.empty() && segments.size() < 4000);
        for (const Orbit::Segment& segment : segments) {
            CHECK_NEAR(segment.a.y, WINDOW.y / 2.0, 1e-3);
            CHECK_NEAR(segment.b.y, WINDOW.y / 2.0, 1e-3);
        }
        check_errors(trace_errors(el, {}, projection, segments, 0.0, 2.0 * PI, 4000), 3000);
    }
}

// An orbit passing 100 km below the eye, looking along it: from the bottom of the window, where it
// is a million times closer than on the far side, to the horizon, and cut at the near plane below
// the eye
void test_trace_close_to_eye() {
    const double r = 1e11, nu_eye = -0.01;
    const Orbit::Elements circle = elements({r, 0.0, 0.0}, {0.0, std::sqrt(MU / r), 0.0});
    const double focal_px = WINDOW.y / 2.0 / std::tan(PI / 8.0);
    const Projection projection = {.kind = Projection::Kind::PERSPECTIVE,
            .eye = circle.position_at(nu_eye) + Vec(0.0, 0.0, 1e5), .right = {1.0, 0.0, 0.0},
            .down = {0.0, 0.0, -1.0}, .forward = {0.0, 1.0, 0.0}, .scale = focal_px,
            .axis_px = Point(WINDOW) / 2.0, .near_m = 1e3, .reference_scale = focal_px / 1e9};
    const auto segments = trace(circle, projection);
    CHECK(!segments.empty() && segments.size() < 4000);
    // Within 1e7 m of the eye, and beyond
    check_errors(trace_errors(circle, {}, projection, segments, nu_eye, nu_eye + 1e-4, 20000),
            1000);
    check_errors(trace_errors(circle, {}, projection, segments, nu_eye, 1.5, 20000), 1000);
    const auto bottom = std::find_if(segments.begin(), segments.end(),
            [](const Orbit::Segment& segment) { return segment.a.y > WINDOW.y - 10.f; });
    CHECK(bottom != segments.end());
}

// The dashes' starts along traced segments, as append_dashes() places them, numbered by how many
// dash periods along the orbit they are
std::vector<std::pair<int64_t, Point>> dash_starts(const std::vector<Orbit::Segment>& segments) {
    using namespace Constants::Graphics;
    const double period = static_cast<double>(ORBIT_DASH_PX) + ORBIT_GAP_PX;
    std::vector<std::pair<int64_t, Point>> starts;
    for (const Orbit::Segment& segment : segments) {
        const double length = segment.arc_b_px - segment.arc_a_px, r = segment.depth_ratio;
        for (auto k = static_cast<int64_t>(std::ceil(segment.arc_a_px / period));
                k * period < segment.arc_b_px; k++) {
            const double f = (k * period - segment.arc_a_px) / length;
            const double t = f * r / (1.0 - f + f * r);
            starts.emplace_back(k, Point(segment.a) + t * (Point(segment.b) - Point(segment.a)));
        }
    }
    return starts;
}

// Dashes keep their world places as the camera turns around the orbit and pans: each one starts
// on screen where the orbit's point as far along it is
void test_dashes_turning() {
    using namespace Constants::Graphics;
    const double period = static_cast<double>(ORBIT_DASH_PX) + ORBIT_GAP_PX;
    const Orbit::Elements el = ellipse();
    const Vec centre(-1e11, 0.0, 0.0);
    using Kind = Projection::Kind;
    const Projection view = camera_view(Kind::PERSPECTIVE, centre, 7e11, 0.6, 0.7);
    const Vec pan = 1e11 * view.right + 6e10 * view.down;
    for (const Projection& moved : {view, camera_view(Kind::PERSPECTIVE, centre, 7e11, 1.3, 0.4),
                 camera_view(Kind::PERSPECTIVE, centre + pan, 7e11, 0.6, 0.7),
                 camera_view(Kind::ORTHOGRAPHIC, centre, 7e11, -2.0, 1.1),
                 camera_view(Kind::PERSPECTIVE, centre + Vec(3e11, 0.0, 0.0), 2e11, 0.2, 0.5)}) {
        const auto starts = dash_starts(trace(el, moved));
        double worst = 0.0;
        for (const auto& [k, start] : starts) {
            const Point expected = window_at_length(el, {}, moved, k * period);
            worst = std::max(worst, (start - expected).length());
        }
        // On the chords, within the tolerance of the orbit
        CHECK(starts.size() > 20 && worst <= TOLERANCE_PX + 0.1);
        if (!(worst <= TOLERANCE_PX + 0.1)) {
            fmt::println("  dash starts {} px off", worst);
        }
    }
}

// Chasing a body along its orbit, 100 km from it and a tenth of a degree above the orbit's plane,
// from behind it or looking back from ahead of it: from the far side, where dashes are too dense
// to see, the orbit comes round to the body, where they spread out on screen. Each segment end
// with dashes at least 2 px apart is where the orbit's point as far along it is.
void test_dashes_chasing() {
    using namespace Constants::Graphics;
    const double period = static_cast<double>(ORBIT_DASH_PX) + ORBIT_GAP_PX;
    const Orbit::Elements el = ellipse();
    const double elevation = 0.1 * PI / 180.0;
    for (const double nu : {2.5, 4.0}) {
        for (const double along : {1.0, -1.0}) {
            const Vec target = el.position_at(nu);
            const Vec ahead = el.position_at(nu + along * 1e-6) - el.position_at(nu);
            // From the target to the eye
            const Vec back = -std::cos(elevation) * ahead / ahead.length()
                             + std::sin(elevation) * Vec(0.0, 0.0, 1.0);
            const Projection projection = camera_view(Projection::Kind::PERSPECTIVE, target, 1e5,
                    std::atan2(back.y, back.x), std::asin(back.z));
            const auto segments = trace(el, projection);
            double worst = 0.0;
            size_t visible = 0;
            for (const Orbit::Segment& segment : segments) {
                const double length = segment.arc_b_px - segment.arc_a_px;
                if (!(period * (segment.b - segment.a).length() >= 2.0 * length)) {
                    continue;
                }
                visible++;
                for (const auto& [end, arc_px] : {std::pair(segment.a, segment.arc_a_px),
                             std::pair(segment.b, segment.arc_b_px)}) {
                    worst = std::max(worst,
                            (window_at_length(el, {}, projection, arc_px) - Point(end)).length());
                }
            }
            CHECK(visible > 0 && worst <= TOLERANCE_PX + 0.1);
            if (!(worst <= TOLERANCE_PX + 0.1)) {
                fmt::println("  chasing at {} ({}): dashes {} px off", nu, along, worst);
            }
        }
    }
}

// A selection of committed Solar System bodies, treated as one body, and the generator's elements
// of its orbit
struct Golden {
    std::vector<std::string> selection;
    std::string primary;  // "" for none
    uint32_t inner_count;
    double semi_major_axis;  // m
    double eccentricity;
    double inclination;      // rad
    double tolerance;        // relative on the semi-major axis, absolute on the rest
};

// Elements at t = 0 of the committed solar-system.csv, JPL Horizons' states at J2000, as the
// generator's bound pairs have them: around the barycentre of each primary with the orbiters inside
// it by semi-major axis, like the attractors here, which count them by distance. Halley's inner
// bodies by distance include Uranus and its moons; Ceres' and Uranus' differ by a body too light
// to count. The x-y plane is the ecliptic: the Moon is inclined to it by 5 degrees, Pluto by 17,
// Uranus' and Pluto's moons by 98 and 113, and Triton and Halley go round the other way.
void test_golden(const char* csv_path, const char* config_path) {
    const Bodies bodies = IO::parse_csv(csv_path, false);
    const Vec* const pos = bodies.pos_data();
    const Vec* const vel = bodies.vel_data();
    using namespace Constants::Graphics;
    const std::vector<uint32_t> named = find_named_bodies(bodies, NAMED_GROUP_MAX_SIZE,
            NAMED_SEQUENCE_MAX_SIZE, NAMED_BODIES_MAX);
    CHECK(named.size() == 44);
    const std::vector<int32_t> primaries = Orbit::find_primaries(named, bodies.mass_data(), pos);
    const auto index = [&bodies](const std::string& id) {
        for (uint32_t i = 0; i < bodies.n; i++) {
            if (bodies.id(i) == id) {
                return i;
            }
        }
        CHECK(!"body in the CSV");
        return 0u;
    };
    const auto rank = [&](const std::string& id) {
        return static_cast<uint32_t>(std::find(named.begin(), named.end(), index(id))
                                     - named.begin());
    };
    const auto satellite_ids = [&](const std::string& id) {
        std::vector<std::string> ids;
        for (const uint32_t satellite : Orbit::find_satellites(rank(id), named, primaries,
                     bodies.mass_data(), pos)) {
            ids.push_back(bodies.id(named[satellite]));
        }
        std::sort(ids.begin(), ids.end());
        return ids;
    };

    struct Result {
        std::optional<Orbit::Attractor> attractor;
        std::optional<Orbit::Elements> elements;
    };
    // Bodies selected together, treated as one
    const auto inspect = [&](const std::vector<std::string>& selection) {
        std::vector<uint32_t> members;
        std::vector<uint8_t> excluded(named.size(), 0);
        for (const auto& id : selection) {
            members.push_back(index(id));
            excluded[rank(id)] = 1;
        }
        const Orbit::Target target = Orbit::barycentre(members, bodies.mass_data(), pos, vel);
        Result result;
        result.attractor = Orbit::find_attractor(target, named, primaries, bodies.mass_data(),
                pos, vel, excluded);
        if (result.attractor) {
            result.elements = Orbit::elements(target.pos - result.attractor->pos,
                    target.vel - result.attractor->vel, G * (target.mass + result.attractor->mass));
        }
        return result;
    };
    // A single body, as the inspector shows it: with its satellites
    const auto body_orbit = [&](const std::string& id) {
        return Orbit::body_orbit(index(id), rank(id), named, primaries, bodies.mass_data(),
                pos, vel);
    };
    const auto inspect_body = [&](const std::string& id) {
        const auto orbit = body_orbit(id);
        return orbit ? Result{orbit->attractor, orbit->elements} : Result{};
    };

    const std::vector<Golden> golden = {
            {{"Mercury"}, "Sun", 0, 57'909'068'294.6, 0.2056302934, 7.00501430 * DEG, 1e-8},
            {{"Venus"}, "Sun", 1, 108'208'129'545, 0.0067556366, 3.39458983 * DEG, 1e-8},
            {{"Earth", "Moon"}, "Sun", 2, 149'596'812'967, 0.0166990470, 0.00011010 * DEG, 1e-8},
            {{"Mars", "Phobos", "Deimos"}, "Sun", 4, 227'940'667'688, 0.0933197193,
                    1.84987847 * DEG, 1e-8},
            {{"Jupiter", "Io", "Europa", "Ganymede", "Callisto"}, "Sun", 11, 778'546'023'119,
                    0.0487763062, 1.30463346 * DEG, 1e-8},
            {{"Saturn", "Mimas", "Enceladus", "Tethys", "Dione", "Rhea", "Titan", "Hyperion",
                     "Iapetus"},
                    "Sun", 16, 1'426'518'048'166, 0.0528238205, 2.48583256 * DEG, 1e-8},
            {{"Uranus", "Miranda", "Ariel", "Umbriel", "Titania", "Oberon"}, "Sun", 25,
                    2'871'576'713'443, 0.0470508902, 0.77220373 * DEG, 1e-8},
            {{"Neptune", "Proteus", "Triton", "Nereid"}, "Sun", 32, 4'498'774'930'901,
                    0.0086778670, 1.77020799 * DEG, 1e-8},
            {{"Pluto", "Charon", "Nix", "Hydra"}, "Sun", 36, 5'907'233'032'384, 0.2489763396,
                    17.14055929 * DEG, 1e-8},
            {{"Moon"}, "Earth", 0, 381'874'524.850, 0.0631472168, 5.24027300 * DEG, 1e-8},
            {{"Phobos"}, "Mars", 0, 9'378'610.12452, 0.0146984403, 26.05670196 * DEG, 1e-8},
            {{"Deimos"}, "Mars", 1, 23'458'180.4920, 0.0003298804, 27.56936984 * DEG, 1e-8},
            {{"Io"}, "Jupiter", 0, 422'036'431.484, 0.0047156889, 2.21261776 * DEG, 1e-8},
            {{"Callisto"}, "Jupiter", 3, 1'882'852'288.84, 0.0074237198, 2.01691606 * DEG, 1e-8},
            {{"Titan"}, "Saturn", 5, 1'221'929'721.82, 0.0286054806, 27.71833660 * DEG, 1e-8},
            {{"Iapetus"}, "Saturn", 7, 3'561'197'573.69, 0.0283429347, 17.23866685 * DEG, 1e-8},
            {{"Triton"}, "Neptune", 1, 354'765'524.338, 0.0001444357, 130.26140846 * DEG, 1e-8},
            {{"Nereid"}, "Neptune", 2, 5'514'220'562.02, 0.7501102761, 5.06830521 * DEG, 1e-8},
            {{"Charon"}, "Pluto", 0, 19'595'787.3765, 0.0001599642, 112.89080977 * DEG, 1e-8},
            {{"Nix"}, "Pluto", 1, 49'205'973.4822, 0.0134539469, 112.88867065 * DEG, 1e-8},
            {{"Hydra"}, "Pluto", 2, 65'355'197.2239, 0.0154335634, 112.70418040 * DEG, 1e-8},
            {{"Ceres"}, "Sun", 9, 413'852'265'202, 0.0783550488, 10.58337415 * DEG, 1e-8},
            {{"Eris"}, "Sun", 42, 10'147'991'943'734, 0.4384299849, 43.99285595 * DEG, 1e-8},
            {{"Halley"}, "Sun", 31, 2'672'498'799'085, 0.9672688563, 162.24709631 * DEG, 1e-4},
            // Not merged with the Moon, whose primary is in the target
            {{"Earth"}, "Sun", 2, 149'664'490'966, 0.0171153334, 0.00042455 * DEG, 1e-8},
            {{"Sun"}, "", 0, 0.0, 0.0, 0.0, 0.0}};

    const auto check_row = [&bodies](const Golden& row, const Result& result) {
        if (row.primary.empty()) {
            CHECK(!result.attractor);
            return;
        }
        CHECK(result.attractor && result.elements);
        if (!result.attractor || !result.elements) {
            fmt::println("  {}: no orbit", row.selection.front());
            return;
        }
        const Orbit::Elements& el = *result.elements;
        const std::string& id = row.selection.front();
        const bool ok = bodies.id(result.attractor->primary) == row.primary
                        && result.attractor->inner_count == row.inner_count
                        && std::abs(el.semi_major_axis / row.semi_major_axis - 1.0)
                                   <= row.tolerance
                        && std::abs(el.eccentricity - row.eccentricity) <= row.tolerance
                        && std::abs(el.inclination - row.inclination) <= row.tolerance
                        && el.ascending_node && el.argument_of_periapsis;
        CHECK(ok);
        if (!ok) {
            fmt::println("  {}: {} (+{} inner), a = {} m, e = {}, i = {} deg", id,
                    bodies.id(result.attractor->primary), result.attractor->inner_count,
                    el.semi_major_axis, el.eccentricity, el.inclination / DEG);
        }
    };
    size_t body_rows = 0;
    for (const Golden& row : golden) {
        check_row(row, inspect(row.selection));
        // Rows of a body with all its satellites: the body alone, as the inspector shows it
        std::vector<std::string> others(row.selection.begin() + 1, row.selection.end());
        std::sort(others.begin(), others.end());
        if (satellite_ids(row.selection.front()) == others) {
            check_row(row, inspect_body(row.selection.front()));
            const auto orbit = body_orbit(row.selection.front());
            CHECK(!orbit || orbit->satellite_count == others.size());
            body_rows++;
        }
    }
    // All but the Earth without the Moon, and the Sun with everything
    CHECK(body_rows == golden.size() - 2);
    CHECK(satellite_ids("Pluto") == std::vector<std::string>({"Charon", "Hydra", "Nix"}));
    CHECK(satellite_ids("Saturn").size() == 8 && satellite_ids("Sun").size() == 43);
    CHECK(satellite_ids("Moon").empty() && satellite_ids("Halley").empty());

    // Times to the next periapsis and directions
    const auto time_to_periapsis = [&](const std::vector<std::string>& selection) {
        const Result result = inspect(selection);
        return result.elements ? result.elements->time_to_periapsis : -1.0;
    };
    CHECK_REL(time_to_periapsis({"Earth", "Moon"}), 214'906.01, 1e-6);
    CHECK_REL(time_to_periapsis({"Moon"}), 1'383'184.63, 1e-6);
    CHECK_REL(time_to_periapsis({"Nix"}), 153'599.08, 1e-6);
    const auto angular_momentum = [&](const std::string& id) {
        const Result result = inspect({id});
        return result.elements ? result.elements->angular_momentum.z : 0.0;
    };
    const auto retrograde = [&](const std::string& id) {
        const Result result = inspect({id});
        return result.elements
               && Orbit::retrograde(result.elements->angular_momentum, *result.attractor, named,
                       primaries, pos, vel);
    };
    CHECK(angular_momentum("Triton") < 0.0 && retrograde("Triton"));
    CHECK(angular_momentum("Earth") > 0.0 && !retrograde("Earth"));
    CHECK(!retrograde("Moon") && !retrograde("Nereid"));
    // More than 90 degrees from their planets' orbits, which their planets' equators are too
    CHECK(retrograde("Nix") && retrograde("Ariel"));
    // Halley goes round the Sun, which has no primary, the other way than +z turns
    CHECK(angular_momentum("Halley") < 0.0 && retrograde("Halley"));
    // As the inspector shows them
    for (const char* id : {"Triton", "Earth", "Moon", "Nereid", "Nix", "Ariel", "Halley"}) {
        const auto orbit = body_orbit(id);
        CHECK(orbit && orbit->retrograde == retrograde(id));
    }

    // With the committed config's poles (the bodies' spin axes): inclinations to the primaries'
    // equators, from the generator's Jacobi orbits, and the moons of Uranus and Pluto prograde
    // with their planets' spins, while Triton goes round against Neptune's and Halley against the
    // Sun's
    std::vector<Vec> poles(named.size());
    for (const auto& [id, data] : Config::read_body_data(config_path)) {
        if (data.pole) {
            poles[rank(id)] = *data.pole;
        }
    }
    const auto with_poles = [&](const std::string& id) {
        return Orbit::body_orbit(index(id), rank(id), named, primaries, bodies.mass_data(), pos,
                vel, poles);
    };
    const std::vector<std::pair<std::string, double>> equator_inclinations = {
            {"Earth", 7.25168106 * DEG}, {"Moon", 20.94230395 * DEG},
            {"Phobos", 1.07520243 * DEG}, {"Deimos", 0.91986040 * DEG}, {"Io", 0.03751033 * DEG},
            {"Callisto", 0.19906938 * DEG}, {"Titan", 0.36004745 * DEG},
            {"Iapetus", 15.47233273 * DEG}, {"Miranda", 4.42776608 * DEG},
            {"Ariel", 0.00272323 * DEG}, {"Triton", 157.33788909 * DEG},
            {"Nereid", 28.83167992 * DEG}, {"Charon", 0.08413790 * DEG}, {"Nix", 0.09452810 * DEG},
            {"Hydra", 0.27135630 * DEG}, {"Halley", 155.22323936 * DEG}};
    for (const auto& [id, inclination] : equator_inclinations) {
        const auto orbit = with_poles(id);
        const bool ok = orbit && orbit->equator_inclination
                        && std::abs(*orbit->equator_inclination - inclination)
                                   <= (id == "Halley" ? 1e-4 : 1e-8);
        CHECK(ok);
        if (!ok && orbit && orbit->equator_inclination) {
            fmt::println("  {}: {} deg to the equator", id, *orbit->equator_inclination / DEG);
        }
        CHECK(orbit && orbit->retrograde == (id == "Triton" || id == "Halley"));
    }
    for (const char* id : {"Umbriel", "Titania", "Oberon", "Venus", "Mercury", "Ceres"}) {
        const auto orbit = with_poles(id);
        CHECK(orbit && !orbit->retrograde);
    }
    // The Sun's pole gives the bodies around it an equator, and it orbits nothing
    CHECK(with_poles("Venus") && with_poles("Venus")->equator_inclination);
    CHECK(!with_poles("Sun"));
}
}  // namespace


// test-orbit [solar-system.csv solar-system.json]: with them, also checks the committed Solar
// System
int main(int argc, const char* argv[]) {
    Log::verbosity = Log::Verbosity::WARNING;
    test_circular();
    test_ellipse();
    test_from_elements();
    test_hyperbola();
    test_parabola();
    test_arc_length();
    test_nearly_radial();
    test_far_near_parabolic();
    test_time_to_periapsis_edges();
    test_degenerate();
    test_rotated();
    test_orientation();
    test_equatorial();
    test_primaries();
    test_attractors();
    test_satellites();
    test_binary_primaries();
    test_twin_with_planet();
    test_twin_moons();
    test_sphere_of_influence();
    test_inclined_hierarchy();
    test_poles();
    test_trace_visible();
    test_trace_deep_zoom();
    test_trace_off_screen();
    test_trace_open();
    test_dashes();
    test_dashes_stay_put();
    test_trace_oblique();
    test_trace_near_plane();
    test_trace_behind();
    test_trace_edge_on();
    test_trace_close_to_eye();
    test_dashes_turning();
    test_dashes_chasing();
    test_dashes_bounded();
    if (argc > 2) {
        test_golden(argv[1], argv[2]);
    }
    return Check::result();
}
