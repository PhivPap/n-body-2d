#include "Orbit/Orbit.hpp"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cmath>
#include <limits>
#include <numbers>

#include "Constants/Constants.hpp"


namespace {
constexpr double PI = std::numbers::pi;
constexpr double INF = std::numeric_limits<double>::infinity();
// Below this eccentricity the periapsis direction is noise: the body is taken to be at it
constexpr double CIRCULAR_ECCENTRICITY = 1e-12;
// Below this sine of the inclination the ascending node is noise: the orbit is taken to be in the
// x-y plane
constexpr double EQUATORIAL_SINE = 1e-12;
// Lengths along an orbit beyond this many pixels can't place dashes to the pixel in double
// precision: past it, dashes start wherever a visible stretch of the orbit does
constexpr double MAX_ANCHORED_ARC_PX = 1e14;
// Where chords are this many times longer on screen for their length along the orbit than the
// least since it was last measured, the length along the orbit is measured anew
constexpr double REMEASURE_SPREAD = 4.0;

using Point = sf::Vector2<double>;  // a window position [px]

// An angle in [0, 2 pi), from atan2's (-pi, pi]: the tiniest negative angles round to 2 pi
double full_turn(double angle) {
    const double turned = angle < 0.0 ? angle + 2.0 * PI : angle;
    return turned < 2.0 * PI ? turned : 0.0;
}

// 1 - e, from p = a (1 - e^2): > 0 for closed orbits, 0 for parabolas, < 0 for open orbits. Unlike
// e, it keeps its precision near e = 1, where nearly radial orbits have e = 1 to double precision.
double one_minus_e(const Orbit::Elements& el) {
    return el.semi_latus_rectum / (el.semi_major_axis * (1.0 + el.eccentricity));
}

// x - sin(x) and sinh(x) - x, without the cancellation of small x: they keep Kepler's equations
// precise near e = 1 and at small anomalies
double x_minus_sin(double x) {
    if (std::abs(x) > 0.5) {
        return x - std::sin(x);
    }
    double term = x * x * x / 6.0, sum = 0.0;
    for (int k = 2; k <= 10; k++) {
        sum += term;
        term *= -x * x / ((2 * k) * (2 * k + 1));
    }
    return sum;
}

double sinh_minus_x(double x) {
    if (std::abs(x) > 0.5) {
        return std::sinh(x) - x;
    }
    double term = x * x * x / 6.0, sum = 0.0;
    for (int k = 2; k <= 10; k++) {
        sum += term;
        term *= x * x / ((2 * k) * (2 * k + 1));
    }
    return sum;
}

// Time to the next periapsis (inf if leaving on an open orbit), from Kepler's equation, with the
// eccentric anomaly from the radial motion `rv` = r.v rather than from the true anomaly, which
// can't place a nearly radial body. Barker's equation only for exact parabolas: near them, it is
// off by (e - 1) tan^2(nu / 2), which grows without bound far out.
double time_to_periapsis(const Orbit::Elements& el, double rv) {
    const double e = el.eccentricity, a = el.semi_major_axis, p = el.semi_latus_rectum;
    const double mu = el.mu;
    if (el.closed()) {
        if (e < CIRCULAR_ECCENTRICITY) {
            return 0.0;  // at its periapsis, by convention
        }
        // e sin(E) = r.v / sqrt(mu a) and e cos(E) = 1 - r / a
        const double E = std::atan2(rv / std::sqrt(mu * a), 1.0 - el.distance / a);
        const double M = one_minus_e(el) * std::sin(E) + x_minus_sin(E);  // E - e sin(E)
        return (M <= 0.0 ? std::abs(M) : 2.0 * PI - M) / (2.0 * PI) * el.period;
    }
    if (rv >= 0.0) {
        return INF;
    }
    if (a == INF) {
        const double D = rv / std::sqrt(mu * p);  // tan(nu / 2)
        return -0.5 * p * std::sqrt(p / mu) * (D + D * D * D / 3.0);
    }
    // e sinh(F) = r.v / sqrt(-mu a)
    const double minus_a = -a;
    const double F = std::asinh(rv / (e * std::sqrt(mu * minus_a)));
    const double M = -one_minus_e(el) * std::sinh(F) + sinh_minus_x(F);  // e sinh(F) - F
    return -M * minus_a * std::sqrt(minus_a / mu);
}

// Carlson's symmetric elliptic integrals R_F(x, y, z) and R_D(x, y, z), for x, y, z >= 0 with at
// most one of them 0 (z > 0 for R_D), by duplication (Numerical Recipes, 3rd ed., 6.12)
double carlson_rf(double x, double y, double z) {
    constexpr double TOLERANCE = 0.0025;  // relative error below TOLERANCE^6 / 4
    double mean = 0.0, dx = 0.0, dy = 0.0, dz = 0.0;
    for (int i = 0; i < 64; i++) {
        const double sx = std::sqrt(x), sy = std::sqrt(y), sz = std::sqrt(z);
        const double lambda = sx * (sy + sz) + sy * sz;
        x = 0.25 * (x + lambda);
        y = 0.25 * (y + lambda);
        z = 0.25 * (z + lambda);
        mean = (x + y + z) / 3.0;
        dx = (mean - x) / mean;
        dy = (mean - y) / mean;
        dz = (mean - z) / mean;
        if (!(std::max({std::abs(dx), std::abs(dy), std::abs(dz)}) > TOLERANCE)) {
            break;
        }
    }
    const double e2 = dx * dy - dz * dz, e3 = dx * dy * dz;
    return (1.0 + (e2 / 24.0 - 0.1 - 3.0 / 44.0 * e3) * e2 + e3 / 14.0) / std::sqrt(mean);
}

double carlson_rd(double x, double y, double z) {
    constexpr double TOLERANCE = 0.0015;
    double sum = 0.0, factor = 1.0, mean = 0.0, dx = 0.0, dy = 0.0, dz = 0.0;
    for (int i = 0; i < 64; i++) {
        const double sx = std::sqrt(x), sy = std::sqrt(y), sz = std::sqrt(z);
        const double lambda = sx * (sy + sz) + sy * sz;
        sum += factor / (sz * (z + lambda));
        factor *= 0.25;
        x = 0.25 * (x + lambda);
        y = 0.25 * (y + lambda);
        z = 0.25 * (z + lambda);
        mean = 0.2 * (x + y + 3.0 * z);
        dx = (mean - x) / mean;
        dy = (mean - y) / mean;
        dz = (mean - z) / mean;
        if (!(std::max({std::abs(dx), std::abs(dy), std::abs(dz)}) > TOLERANCE)) {
            break;
        }
    }
    const double ea = dx * dy, eb = dz * dz, ec = ea - eb, ed = ea - 6.0 * eb, ee = ed + 2.0 * ec;
    return 3.0 * sum
           + factor
                     * (1.0 + ed * (-3.0 / 14.0 + 9.0 / 88.0 * ed - 9.0 / 52.0 * dz * ee)
                             + dz * (ee / 6.0 + dz * (-9.0 / 22.0 * ec + dz * 3.0 / 26.0 * ea)))
                     / (mean * std::sqrt(mean));
}

// The conics' lengths from the periapsis, in Carlson's forms scaled by p, which keep them precise
// near e = 1: the ellipse's and the hyperbola's both tend to the parabola's there.
// An ellipse, x = a cos E and y = b sin E from its centre, has ds = a sqrt(1 - e^2 cos^2 E) dE,
// and for 0 <= E <= pi/2 a length of p sin E (R_F(X) + (e^2 / 3) sin^2 E R_D(X)), with
// X = (k cos^2 E, k + e^2 sin^2 E, k) and k = 1 - e^2 (DLMF 19.25.9 with a negative parameter)
double ellipse_arc_length(const Orbit::Elements& el, double nu) {
    const double e = el.eccentricity, p = el.semi_latus_rectum, one_minus = one_minus_e(el);
    const double k = one_minus * (1.0 + e);
    const auto from_periapsis = [e, p, k](double E) {
        const double s = std::sin(E), c = std::cos(E);
        const double x = k * c * c, y = k + e * e * s * s;
        return p * s * (carlson_rf(x, y, k) + e * e / 3.0 * s * s * carlson_rd(x, y, k));
    };
    const double quarter = from_periapsis(PI / 2.0);  // of the perimeter
    const double turns = std::floor((nu + PI) / (2.0 * PI));
    const double nu_in_turn = nu - 2.0 * PI * turns;  // [-pi, pi)
    const double E = std::abs(2.0 * std::atan2(std::sqrt(one_minus) * std::sin(nu_in_turn / 2.0),
                                     std::sqrt(1.0 + e) * std::cos(nu_in_turn / 2.0)));
    // Symmetric about E = pi/2
    const double length =
            E <= PI / 2.0 ? from_periapsis(E) : 2.0 * quarter - from_periapsis(PI - E);
    return 4.0 * quarter * turns + std::copysign(length, nu_in_turn);
}

// A hyperbola, x = |a| cosh F and y = b sinh F from its centre, has
// ds = |a| sqrt(k + e^2 sinh^2 F) dF with k = e^2 - 1. Through tan(psi) = sinh F and by parts, its
// length is p (sinh F sqrt(k + tanh^2 F) / k - (tanh^3 F / 3) R_D(k / cosh^2 F, k + tanh^2 F, k)).
double hyperbola_arc_length(const Orbit::Elements& el, double nu) {
    const double e = el.eccentricity, p = el.semi_latus_rectum, e_minus_1 = -one_minus_e(el);
    const double k = e_minus_1 * (e + 1.0);
    const double F = 2.0 * std::atanh(std::sqrt(e_minus_1 / (e + 1.0)) * std::tan(nu / 2.0));
    const double t = std::tanh(F), c = std::cosh(F);
    const double y = k + t * t;
    return p * (std::sinh(F) * std::sqrt(y) / k - t * t * t / 3.0 * carlson_rd(k / (c * c), y, k));
}

// A parabola has ds = (p / 2) sec^3(nu / 2) dnu
double parabola_arc_length(const Orbit::Elements& el, double nu) {
    const double t = std::tan(nu / 2.0);
    return el.semi_latus_rectum / 2.0 * (t * std::sqrt(1.0 + t * t) + std::asinh(t));
}

// The orbit's radius at true anomaly nu, from 1 + e cos(nu) = (1 - e) + 2 e cos^2(nu / 2), which
// unlike the left side keeps nearly radial orbits' apoapses and asymptotes
double radius_at(const Orbit::Elements& el, double nu) {
    const double half_cos = std::cos(nu / 2.0);
    return el.semi_latus_rectum
           / (one_minus_e(el) + 2.0 * el.eccentricity * half_cos * half_cos);
}

// The direction from the focus to true anomaly nu
Orbit::Vec direction_at(const Orbit::Elements& el, double nu) {
    return std::cos(nu) * el.perifocal_p + std::sin(nu) * el.perifocal_q;
}

struct Sphere {
    Orbit::Vec centre;  // relative to the focus
    double radius;
};

// A sphere that contains the arc nu0..nu1 (nu0 < nu1): around the annular sector between the
// arc's directions and its smallest and largest radius, which it has at its ends or at an apsis.
// Centred on the sector's bisector, less than a right angle from its edges, it reaches furthest
// at the sector's corners. An arc of length L would lie within L / 2 of its chord's midpoint, but
// arc_length() costs elliptic integrals.
Sphere sector_sphere(const Orbit::Elements& el, double nu0, double nu1) {
    const double r0 = radius_at(el, nu0), r1 = radius_at(el, nu1);
    double r_lo = std::min(r0, r1), r_hi = std::max(r0, r1);
    if ((nu0 <= 0.0 && nu1 >= 0.0) || (nu0 <= 2.0 * PI && nu1 >= 2.0 * PI)) {
        r_lo = el.periapsis;
    }
    if (el.closed() && nu0 <= PI && nu1 >= PI) {
        r_hi = el.apoapsis;
    }
    const double half = 0.5 * (nu1 - nu0);
    if (half >= PI / 2.0) {
        return {{}, r_hi};
    }
    const double c = std::cos(half), s = std::sin(half);
    const double centre = 0.5 * (r_lo * c + r_hi);  // between the inner chord and the outer arc
    const auto corner_squared = [&](double r) {
        return (r * c - centre) * (r * c - centre) + (r * s) * (r * s);
    };
    return {centre * direction_at(el, 0.5 * (nu0 + nu1)),
            std::sqrt(std::max(corner_squared(r_lo), corner_squared(r_hi)))};
}

// Refines the conic's arcs into chords whose projections are flat enough, skipping arcs that can't
// reach the window. Positions are in camera coordinates, the orbit's rotated and added to its
// focus's, which keeps them precise at any zoom.
class Tracer {
public:
    // Arcs are halved down to INITIAL_DEPTH before chords are kept, and at most to MAX_DEPTH
    static constexpr uint32_t INITIAL_DEPTH =
            std::countr_zero(Constants::Graphics::ORBIT_INITIAL_SEGMENTS);
    static constexpr uint32_t MAX_DEPTH = INITIAL_DEPTH + Constants::Graphics::ORBIT_MAX_DEPTH;

    Tracer(const Orbit::Elements& el, Orbit::Vec focus, const Projection& projection,
            sf::Vector2f window_size, double tolerance_px, double margin_px,
            std::vector<Orbit::Segment>& out)
            : el(el), projection(projection), frustum(projection, Point(window_size), margin_px),
              focus_camera(projection.to_camera(focus)), lo(-margin_px, -margin_px),
              hi(Point(window_size) + Point(margin_px, margin_px)), tolerance_px(tolerance_px),
              out(out), max_size(out.size() + Constants::Graphics::ORBIT_MAX_SEGMENTS) {}

    Orbit::Vec camera_at(double nu) const {
        return focus_camera + projection.camera_offset(el.position_at(nu));
    }

    // Whether the window, seen on the orbit's plane, reaches past the periapsis: the corners of the
    // window grown by the margin, where their rays meet the plane, all closer to the focus than the
    // periapsis can't show the orbit, which keeps out of that circle, as when zoomed in near the
    // focus of an orbit larger than the view. What the window shows of the plane is the hull of
    // those points, unless a corner's ray misses the plane, or meets it behind the near plane.
    bool ring_reaches_window() const {
        const Orbit::Vec normal =
                projection.camera_offset(el.angular_momentum / el.angular_momentum_norm);
        const bool perspective = projection.kind == Projection::Kind::PERSPECTIVE;
        for (const Point corner : {lo, Point(hi.x, lo.y), hi, Point(lo.x, hi.y)}) {
            const Orbit::Vec across((corner.x - projection.axis_px.x) / projection.scale,
                    (corner.y - projection.axis_px.y) / projection.scale, 0.0);
            const Orbit::Vec ray = perspective ? across + Orbit::Vec(0.0, 0.0, 1.0)
                                               : Orbit::Vec(0.0, 0.0, 1.0);
            const Orbit::Vec origin = perspective ? Orbit::Vec() : across;
            const double depth = (focus_camera - origin).dot(normal) / ray.dot(normal);
            if (!(perspective ? depth >= projection.near_m : std::isfinite(depth))
                    || !((origin + depth * ray - focus_camera).length() < el.periapsis)) {
                return true;
            }
        }
        return false;
    }

    // The arc nu0..nu1, whose ends are at c0 and c1. Its bounding sphere is tested against the
    // frustum until one is wholly inside it (`inside`); `in_front` once one was wholly in front of
    // the near plane. From INITIAL_DEPTH on, arcs turn little enough for their midpoint to tell
    // how far their chord is from them on screen (flat()).
    void refine(double nu0, double nu1, Orbit::Vec c0, Orbit::Vec c1, uint32_t depth,
            bool inside, bool in_front) {
        if (out.size() >= max_size) {
            return;
        }
        if (!inside) {
            const Sphere sphere = sector_sphere(el, nu0, nu1);
            const Orbit::Vec centre = focus_camera + projection.camera_offset(sphere.centre);
            if (!frustum.reaches(centre, sphere.radius)) {
                return;
            }
            inside = frustum.contains(centre, sphere.radius);
            in_front = in_front || inside || projection.kind == Projection::Kind::ORTHOGRAPHIC
                       || centre.z - sphere.radius >= projection.near_m;
        }
        const double nu_mid = 0.5 * (nu0 + nu1);
        const Orbit::Vec c_mid = camera_at(nu_mid);
        if (depth >= INITIAL_DEPTH && (depth >= MAX_DEPTH || flat(c0, c_mid, c1, in_front))) {
            keep(nu0, nu1, c0, c_mid, c1, in_front);
            return;
        }
        refine(nu0, nu_mid, c0, c_mid, depth + 1, inside, in_front);
        refine(nu_mid, nu1, c_mid, c1, depth + 1, inside, in_front);
    }

private:
    Point window(Orbit::Vec camera) const {
        const Orbit::Vec w = projection.camera_to_window(camera);
        return {w.x, w.y};
    }

    // Whether the chord of an arc is within the tolerance of it on screen, from how far the
    // arc's midpoint is from the chord's. In front of the near plane, that is on screen: in
    // perspective, the depth between them also moves points along the chord, where dashes fall.
    // Otherwise it is in camera coordinates, which at the near depth and inside the window move a
    // point by up to about twice as many pixels as the scale over that depth. Halving arcs that
    // may cross the near plane to MAX_DEPTH instead would take exponentially many halvings for an
    // orbit along it, whose arcs' spheres all reach in front of it.
    bool flat(Orbit::Vec c0, Orbit::Vec c_mid, Orbit::Vec c1, bool in_front) const {
        if (in_front) {
            return (window(c_mid) - window(0.5 * (c0 + c1))).length() <= tolerance_px;
        }
        return 2.0 * (c_mid - 0.5 * (c0 + c1)).length() * projection.scale / projection.near_m
               <= tolerance_px;
    }

    // Keeps the chord c0..c1 of the arc nu0..nu1, whose midpoint is at c_mid, cut at the near
    // plane unless the arc is in front of it, and clipped to the window, with how far along the
    // orbit its ends are (along()). The arc's length comes from the chords to its midpoint and
    // between its ends (Richardson's extrapolation, exact to the fourth order), so that dashes
    // keep their places to a fraction of a pixel however the window cuts the orbit into
    // stretches.
    void keep(double nu0, double nu1, Orbit::Vec c0, Orbit::Vec c_mid, Orbit::Vec c1,
            bool in_front) {
        const double length_px = (4.0 * ((c_mid - c0).length() + (c1 - c_mid).length())
                                         - (c1 - c0).length())
                                 / 3.0 * projection.reference_scale;
        // The part s0..s1 of the chord in front of the near plane
        double s0 = 0.0, s1 = 1.0;
        if (!in_front) {
            const double near = projection.near_m;
            if (!(c0.z >= near || c1.z >= near)) {
                along(nu0, nu1, length_px, 0.0);
                return;
            }
            if (c0.z < near) {
                s0 = (near - c0.z) / (c1.z - c0.z);
            }
            if (c1.z < near) {
                s1 = (near - c0.z) / (c1.z - c0.z);
            }
        }
        const Orbit::Vec a = c0 + s0 * (c1 - c0), b = c0 + s1 * (c1 - c0);
        const Point wa = window(a), wb = window(b);
        const double seen_px = (s1 - s0) * length_px;
        const double arc_px =
                along(nu0, nu1, length_px, seen_px > 0.0 ? (wb - wa).length() / seen_px : 0.0);
        if (const auto clipped = clip_segment(wa, wb, lo, hi)) {
            // Where the window cuts the chord, t0..t1 of it on screen: in perspective, the inverse
            // depth varies linearly between its ends on screen, and so does the fraction of the
            // chord over the depth
            const bool perspective = projection.kind == Projection::Kind::PERSPECTIVE;
            const auto inverse_depth = [&](double t) {
                return perspective ? (1.0 - t) / a.z + t / b.z : 1.0;
            };
            const auto arc_at = [&](double t) {
                const double f = perspective ? t / b.z / inverse_depth(t) : t;
                return arc_px + length_px * (s0 + (s1 - s0) * f);
            };
            const auto depth_at = [&](double t) {
                return perspective ? 1.0 / inverse_depth(t) : a.z + t * (b.z - a.z);
            };
            const auto [t0, t1] = *clipped;
            out.push_back({sf::Vector2f(wa + t0 * (wb - wa)), sf::Vector2f(wa + t1 * (wb - wa)),
                    arc_at(t0), arc_at(t1), inverse_depth(t0) / inverse_depth(t1), depth_at(t0),
                    depth_at(t1)});
        }
    }

    // How far along the orbit the chord nu0..nu1 starts, in pixels at the reference scale, the
    // chord being `length_px` along it and `spread` times as long on screen (0 if unseen): on from
    // the chord before it if they meet, else measured from the periapsis. The sums' errors add up
    // most where arcs are long for their length on screen, like the far side of an orbit seen
    // from close to it, where dashes are too dense to see: so where chords spread out
    // REMEASURE_SPREAD times more than the least since the length was measured, it is measured
    // anew (chasing a body along its orbit, the dashes near it were hundreds of pixels off).
    double along(double nu0, double nu1, double length_px, double spread) {
        const bool starts = nu0 != last_nu1;
        if (starts || spread > REMEASURE_SPREAD * least_spread) {
            const double measured_px = Orbit::arc_length(el, nu0) * projection.reference_scale;
            if (std::abs(measured_px) < MAX_ANCHORED_ARC_PX) {
                arc_end_px = measured_px;
            }
            else if (starts) {
                arc_end_px = 0.0;
            }
            least_spread = spread;
        }
        else {
            least_spread = std::min(least_spread, spread);
        }
        last_nu1 = nu1;
        const double arc_px = arc_end_px;
        arc_end_px += length_px;
        return arc_px;
    }

    const Orbit::Elements& el;
    const Projection& projection;
    const Frustum frustum;
    const Orbit::Vec focus_camera;
    const Point lo, hi;  // the window grown by the margin
    const double tolerance_px;
    std::vector<Orbit::Segment>& out;
    const size_t max_size;
    double last_nu1 = std::numeric_limits<double>::quiet_NaN();  // where the last chord ended
    double arc_end_px = 0.0;                                     // and how far along the orbit
    double least_spread = 0.0;                                   // since it was measured (along())
};

// Whether a body at `distance` from P (of mass `mass`) is inside P's sphere of influence, P being
// `outer_distance` from the body it orbits (of mass `outer_mass`): whether P's m / d^3 at the
// body is at least that one's at P. False for NaNs.
bool inside_sphere(double mass, double distance, double outer_mass, double outer_distance) {
    return mass / (distance * distance * distance)
           >= outer_mass / (outer_distance * outer_distance * outer_distance);
}

// Whether the named body of rank `rank` belongs to a target (`excluded` is empty for none)
bool is_excluded(std::span<const uint8_t> excluded, uint32_t rank) {
    return !excluded.empty() && excluded[rank] != 0;
}

// From the named body of rank `rank` up its chain of primaries, to the first body whose sphere of
// influence a target at `target_pos` is in, short of the target's own bodies
uint32_t climb_primaries(uint32_t rank, Orbit::Vec target_pos, std::span<const uint32_t> named,
        std::span<const int32_t> primaries, const double* mass, const Orbit::Vec* pos,
        std::span<const uint8_t> excluded) {
    for (uint32_t hop = 0; hop < Orbit::MAX_PRIMARY_HOPS && primaries[rank] >= 0; hop++) {
        const auto outer = static_cast<uint32_t>(primaries[rank]);
        const uint32_t p = named[rank], q = named[outer];
        if (is_excluded(excluded, outer)
                || inside_sphere(mass[p], (pos[p] - target_pos).length(), mass[q],
                        (pos[q] - pos[p]).length())) {
            break;
        }
        rank = outer;
    }
    return rank;
}
}  // namespace


namespace Orbit {
Vec Elements::position_at(double nu) const {
    return radius_at(*this, nu) * direction_at(*this, nu);
}

std::optional<Elements> elements(Vec rel_pos, Vec rel_vel, double mu) {
    const double distance = rel_pos.length();
    if (!(mu > 0.0 && distance > 0.0) || !std::isfinite(mu) || !std::isfinite(distance)
            || !std::isfinite(rel_vel.x) || !std::isfinite(rel_vel.y)
            || !std::isfinite(rel_vel.z)) {
        return std::nullopt;
    }
    Elements el;
    el.mu = mu;
    el.distance = distance;
    const double speed_squared = rel_vel.lengthSquared();
    el.speed = std::sqrt(speed_squared);
    el.angular_momentum = rel_pos.cross(rel_vel);
    const double h = el.angular_momentum.length();
    el.angular_momentum_norm = h;
    const double rv = rel_pos.dot(rel_vel);
    const Vec e_vec = ((speed_squared - mu / distance) * rel_pos - rv * rel_vel) / mu;
    const double p = h * h / mu;
    if (!(p > 0.0)) {
        return std::nullopt;
    }
    // The energy, not e, tells closed orbits from open ones and gives the semi-major axis: nearly
    // radial orbits have e = 1 to double precision, bound or not, and elsewhere near e = 1 the
    // energy's sign is as reliable as e's at the periapsis, and more so farther out
    const double energy = speed_squared / 2.0 - mu / distance;
    double e = e_vec.length();
    if (energy < 0.0) {
        e = std::min(e, std::nextafter(1.0, 0.0));
    }
    else if (energy > 0.0) {
        e = std::max(e, std::nextafter(1.0, 2.0));
    }
    else {
        e = 1.0;
    }
    el.eccentricity = e;
    el.semi_latus_rectum = p;
    el.semi_major_axis = energy == 0.0 ? INF : -mu / (2.0 * energy);
    el.periapsis = p / (1.0 + e);
    el.apoapsis = el.closed() ? el.semi_major_axis * (1.0 + e) : INF;
    // The perifocal basis in the plane normal to h, which rounding leaves e_vec only nearly in
    const Vec normal = el.angular_momentum / h;
    const Vec towards_periapsis = e < CIRCULAR_ECCENTRICITY ? rel_pos : e_vec;
    const Vec in_plane = towards_periapsis - towards_periapsis.dot(normal) * normal;
    el.perifocal_p = in_plane / in_plane.length();
    el.perifocal_q = normal.cross(el.perifocal_p);
    if (e < CIRCULAR_ECCENTRICITY) {
        el.true_anomaly = 0.0;
    }
    else {
        const double nu = std::atan2(rel_pos.dot(el.perifocal_q), rel_pos.dot(el.perifocal_p));
        el.true_anomaly = nu == -PI ? PI : nu;
    }
    // The ascending node is where the body rises through the x-y plane: along +z x h, where it
    // is at true anomaly -(the argument of periapsis)
    const double h_xy = std::hypot(el.angular_momentum.x, el.angular_momentum.y);
    el.inclination = std::atan2(h_xy, el.angular_momentum.z);
    if (h_xy >= EQUATORIAL_SINE * h) {
        const Vec node = Vec(-el.angular_momentum.y, el.angular_momentum.x, 0.0) / h_xy;
        el.ascending_node = full_turn(std::atan2(node.y, node.x));
        el.argument_of_periapsis =
                full_turn(std::atan2(-node.dot(el.perifocal_q), node.dot(el.perifocal_p)));
    }
    if (el.closed()) {
        const double a = el.semi_major_axis;
        el.period = 2.0 * PI * a * std::sqrt(a / mu);
        el.excess_speed = 0.0;
    }
    else {
        el.period = INF;
        el.excess_speed = std::sqrt(2.0 * std::max(0.0, energy));
    }
    el.time_to_periapsis = time_to_periapsis(el, rv);

    const auto finite_vec = [](Vec v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    };
    const bool finite = std::isfinite(el.speed) && std::isfinite(h) && std::isfinite(e)
                        && std::isfinite(p) && std::isfinite(el.periapsis)
                        && finite_vec(el.perifocal_p) && finite_vec(el.perifocal_q)
                        && std::isfinite(el.true_anomaly) && std::isfinite(el.excess_speed);
    const bool closed_finite = std::isfinite(el.semi_major_axis) && std::isfinite(el.apoapsis)
                               && std::isfinite(el.period)
                               && std::isfinite(el.time_to_periapsis);
    const bool open_valid = !std::isnan(el.semi_major_axis) && !std::isnan(el.time_to_periapsis);
    if (!finite || !(el.closed() ? closed_finite : open_valid)) {
        return std::nullopt;
    }
    return el;
}

double equator_inclination(Vec angular_momentum, Vec pole) {
    return std::atan2(angular_momentum.cross(pole).length(), angular_momentum.dot(pole));
}

double extent(const Elements& el) {
    using namespace Constants::Graphics;
    return el.closed() ? el.apoapsis
                       : std::max(ORBIT_OPEN_DISTANCE_FACTOR * el.distance,
                                 ORBIT_OPEN_PERIAPSIS_FACTOR * el.periapsis);
}

double arc_length(const Elements& el, double nu) {
    if (el.eccentricity < 1.0) {
        return ellipse_arc_length(el, nu);
    }
    if (el.eccentricity > 1.0) {
        return hyperbola_arc_length(el, nu);
    }
    return parabola_arc_length(el, nu);
}

std::optional<uint32_t> find_primary(double target_mass, Vec target_pos,
        std::span<const uint32_t> named, const double* mass, const Vec* pos,
        std::span<const uint8_t> excluded) {
    std::optional<uint32_t> primary;
    double best_score = 0.0;
    for (uint32_t rank = 0; rank < named.size(); rank++) {
        const uint32_t k = named[rank];
        if (mass[k] < target_mass) {
            break;  // so are the bodies after it
        }
        if (!(mass[k] > 0.0) || is_excluded(excluded, rank)) {
            continue;
        }
        const double distance = (pos[k] - target_pos).length();
        const double score = mass[k] / (distance * distance * distance);
        if (distance > 0.0 && score > best_score) {
            primary = rank;
            best_score = score;
        }
    }
    return primary;
}

std::vector<int32_t> find_primaries(std::span<const uint32_t> named, const double* mass,
        const Vec* pos) {
    std::vector<int32_t> primaries(named.size(), -1);
    // Heaviest first: the chain a body climbs is final
    for (uint32_t rank = 0; rank < named.size(); rank++) {
        const uint32_t k = named[rank];
        if (const auto primary = find_primary(mass[k], pos[k], named.first(rank), mass, pos)) {
            primaries[rank] = static_cast<int32_t>(
                    climb_primaries(*primary, pos[k], named, primaries, mass, pos, {}));
        }
    }
    return primaries;
}

std::vector<uint32_t> find_satellites(uint32_t rank, std::span<const uint32_t> named,
        std::span<const int32_t> primaries, const double* mass, const Vec* pos) {
    assert(primaries.size() == named.size());
    const uint32_t j = named[rank];
    // What the body orbits: its primary, or for the first of equal masses, which has none, the
    // others, listed after it
    int32_t outer = primaries[rank];
    if (outer < 0) {
        if (const auto twin = find_primary(mass[j], pos[j], named.subspan(rank + 1), mass, pos)) {
            outer = static_cast<int32_t>(rank + 1 + *twin);
        }
    }
    const double outer_mass = outer >= 0 ? mass[named[outer]] : 0.0;
    const double outer_distance = outer >= 0 ? (pos[named[outer]] - pos[j]).length() : INF;
    // Lighter bodies are listed after it, and their chains reach it through lighter bodies: one as
    // heavy, a twin, has its own satellites
    std::vector<uint32_t> satellites;
    for (uint32_t other = rank + 1; other < named.size(); other++) {
        int32_t body = static_cast<int32_t>(other);
        for (uint32_t hop = 0; hop < MAX_PRIMARY_HOPS && body > static_cast<int32_t>(rank)
                               && mass[named[body]] < mass[j];
                hop++) {
            const int32_t next = primaries[body];
            if (next == static_cast<int32_t>(rank)) {
                if (inside_sphere(mass[j], (pos[named[body]] - pos[j]).length(), outer_mass,
                            outer_distance)) {
                    satellites.push_back(other);
                }
                break;
            }
            body = next;
        }
    }
    return satellites;
}

Target barycentre(std::span<const uint32_t> members, const double* mass, const Vec* pos,
        const Vec* vel) {
    assert(!members.empty());
    const uint32_t first = members.front();
    Target target{0.0, first, {}, {}};
    for (const uint32_t i : members) {
        target.mass += mass[i];
        target.pos += mass[i] * (pos[i] - pos[first]);
        target.vel += mass[i] * (vel[i] - vel[first]);
        if (mass[i] > mass[target.heaviest]) {
            target.heaviest = i;
        }
    }
    if (target.mass > 0.0) {
        target.pos /= target.mass;
        target.vel /= target.mass;
    }
    else {
        for (const uint32_t i : members) {
            target.pos += pos[i] - pos[first];
            target.vel += vel[i] - vel[first];
        }
        target.pos /= static_cast<double>(members.size());
        target.vel /= static_cast<double>(members.size());
    }
    target.pos += pos[first];
    target.vel += vel[first];
    return target;
}

std::optional<Attractor> find_attractor(const Target& target, std::span<const uint32_t> named,
        std::span<const int32_t> primaries, const double* mass, const Vec* pos, const Vec* vel,
        std::span<const uint8_t> excluded) {
    assert(primaries.size() == named.size());
    assert(excluded.empty() || excluded.size() == named.size());
    const std::optional<uint32_t> nearest_primary_rank =
            find_primary(mass[target.heaviest], target.pos, named, mass, pos, excluded);
    if (!nearest_primary_rank) {
        return std::nullopt;
    }
    const uint32_t primary_rank = climb_primaries(*nearest_primary_rank, target.pos, named,
            primaries, mass, pos, excluded);
    const uint32_t j = named[primary_rank];
    const double target_distance = (pos[j] - target.pos).length();
    // The barycentre is summed relative to the primary, which keeps its precision far from the
    // origin
    Attractor attractor{.primary = j, .primary_rank = primary_rank, .inner_count = 0,
            .mass = mass[j], .pos = {}, .vel = {}};
    // Chains that reach the primary start after it
    const auto primary = static_cast<int32_t>(primary_rank);
    for (uint32_t rank = primary_rank + 1; rank < named.size(); rank++) {
        int32_t body = static_cast<int32_t>(rank);
        for (uint32_t hop = 0;
                hop < MAX_PRIMARY_HOPS && body > primary && !is_excluded(excluded, body); hop++) {
            if (primaries[body] == primary) {
                if ((pos[named[body]] - pos[j]).length() < target_distance) {
                    const uint32_t k = named[rank];
                    attractor.inner_count++;
                    attractor.mass += mass[k];
                    attractor.pos += mass[k] * (pos[k] - pos[j]);
                    attractor.vel += mass[k] * (vel[k] - vel[j]);
                }
                break;
            }
            body = primaries[body];
        }
    }
    attractor.pos = pos[j] + attractor.pos / attractor.mass;
    attractor.vel = vel[j] + attractor.vel / attractor.mass;
    return attractor;
}

bool retrograde(Vec angular_momentum, const Attractor& attractor,
        std::span<const uint32_t> named, std::span<const int32_t> primaries, const Vec* pos,
        const Vec* vel, std::span<const Vec> poles) {
    if (!poles.empty() && poles[attractor.primary_rank] != Vec()) {
        return angular_momentum.dot(poles[attractor.primary_rank]) < 0.0;
    }
    const int32_t outer = primaries[attractor.primary_rank];
    if (outer < 0) {
        return angular_momentum.z < 0.0;
    }
    const uint32_t j = attractor.primary, k = named[outer];
    return (pos[j] - pos[k]).cross(vel[j] - vel[k]).dot(angular_momentum) < 0.0;
}

std::optional<BodyOrbit> body_orbit(uint32_t index, std::optional<uint32_t> rank,
        std::span<const uint32_t> named, std::span<const int32_t> primaries, const double* mass,
        const Vec* pos, const Vec* vel, std::span<const Vec> poles) {
    assert(poles.empty() || poles.size() == named.size());
    std::vector<uint32_t> members{index};
    std::vector<uint8_t> excluded(named.size(), 0);
    if (rank) {
        excluded[*rank] = 1;
        for (const uint32_t satellite : find_satellites(*rank, named, primaries, mass, pos)) {
            members.push_back(named[satellite]);
            excluded[satellite] = 1;
        }
    }
    const Target target = barycentre(members, mass, pos, vel);
    const auto attractor = find_attractor(target, named, primaries, mass, pos, vel, excluded);
    if (!attractor) {
        return std::nullopt;
    }
    const auto el = elements(target.pos - attractor->pos, target.vel - attractor->vel,
            Constants::Simulation::G * (target.mass + attractor->mass));
    if (!el) {
        return std::nullopt;
    }
    const bool has_pole = !poles.empty() && poles[attractor->primary_rank] != Vec();
    return BodyOrbit{.attractor = *attractor, .elements = *el,
            .retrograde = retrograde(el->angular_momentum, *attractor, named, primaries, pos, vel,
                    poles),
            .equator_inclination = has_pole ? std::optional(equator_inclination(
                                                      el->angular_momentum,
                                                      poles[attractor->primary_rank]))
                                            : std::nullopt,
            .satellite_count = static_cast<uint32_t>(members.size() - 1)};
}

void trace(const Elements& el, Vec focus, const Projection& projection,
        sf::Vector2f window_size, std::vector<Segment>& out, double tolerance_px,
        double margin_px) {
    if (!(el.semi_latus_rectum > 0.0) || !std::isfinite(el.semi_latus_rectum)
            || !(projection.scale > 0.0) || !(projection.reference_scale > 0.0)) {
        return;
    }
    // Closed orbits from periapsis to periapsis, open ones out to extent(): there, (1 - e) +
    // 2 e cos^2(nu / 2) = p / extent, which keeps nearly radial orbits' ends finite
    double nu_begin = 0.0, nu_end = 2.0 * PI;
    if (!el.closed()) {
        const double half_cos_squared =
                (el.semi_latus_rectum / extent(el) - one_minus_e(el)) / (2.0 * el.eccentricity);
        nu_end = 2.0 * std::acos(std::sqrt(std::clamp(half_cos_squared, 0.0, 1.0)));
        nu_begin = -nu_end;
    }
    if (!std::isfinite(radius_at(el, nu_end))) {
        return;
    }
    // Zoomed in, most orbits miss the window: the ring test skips those larger than the view
    // around a focus near it, and the first halvings those around foci farther away
    Tracer tracer(el, focus, projection, window_size, tolerance_px, margin_px, out);
    if (!tracer.ring_reaches_window()) {
        return;
    }
    tracer.refine(nu_begin, nu_end, tracer.camera_at(nu_begin), tracer.camera_at(nu_end), 0, false,
            false);
}

void append_dashes(std::span<const Segment> segments, float dash_px, float gap_px,
        sf::Color color, sf::VertexArray& lines, const DepthCode& depth) {
    if (!(dash_px > 0.f && gap_px > 0.f)) {
        return;
    }
    const double base_period = static_cast<double>(dash_px) + gap_px;
    for (const Segment& segment : segments) {
        // The pattern runs along the orbit: a point a fraction f of the way from `a` to `b` along
        // it is f r / (1 - f + f r) of the way on screen, r being the depth ratio
        const double length = segment.arc_b_px - segment.arc_a_px;
        const sf::Vector2f direction = segment.b - segment.a;
        const double r = segment.depth_ratio;
        // How many times shorter the pattern is on screen than at the reference scale where the
        // segment shows least of the orbit, at its deeper end: there a step along the orbit moves
        // the point min(r, 1 / r) times as far as it does on average
        const double squeeze =
                length / std::hypot(direction.x, direction.y) * std::max(r, 1.0 / r);
        if (!(length > 0.0) || !std::isfinite(squeeze)) {
            continue;
        }
        // Squeezed twice or more, the pattern is scaled by the power of two that keeps it at least
        // half as long on screen, so that a segment has at most two dashes per period of its
        // length on screen, however far along the orbit it reaches: an orbit far beyond a target
        // close to the camera spans billions of the target's pixels in a few of the window's.
        // Dashes still start at multiples of the period, and so stay at their places on the orbit.
        const double level = squeeze >= 2.0 ? std::ldexp(1.0, std::ilogb(squeeze)) : 1.0;
        const double period = level * base_period, dash = level * dash_px;
        // The depth's code varies linearly on screen, from one end of the segment to the other
        const float code_a = depth.at(segment.depth_a_m), code_b = depth.at(segment.depth_b_m);
        const auto vertex = [&](double t) {
            const double f = t / length;
            const auto on_screen = static_cast<float>(f * r / (1.0 - f + f * r));
            return sf::Vertex{segment.a + direction * on_screen, color,
                    {code_a + (code_b - code_a) * on_screen, 0.f}};
        };
        const auto append = [&](double t0, double t1) {
            lines.append(vertex(t0));
            lines.append(vertex(t1));
        };
        // Where the segment starts in the pattern: dashes begin at multiples of the period
        double phase = std::fmod(segment.arc_a_px, period);
        if (phase < 0.0) {
            phase += period;
        }
        double t = 0.0;  // along the orbit from the segment's start
        while (t < length) {
            if (phase < dash) {
                append(t, std::min(length, t + dash - phase));
                t += dash - phase;
                phase = dash;
            }
            else {
                t += period - phase;
                phase = 0.0;
            }
        }
    }
}
}  // namespace Orbit
