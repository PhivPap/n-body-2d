#pragma once

#include <cmath>
#include <cstdint>

#include "Constants/Constants.hpp"

// The formulas are compiled for the host and, by nvcc, for the device too: everything here is
// inline, in double precision, and uses only the C math functions that both have (sqrt, fmin,
// fmax), unqualified as CUDA's are. Constant divisors are written as factors: nvcc keeps a double
// division (fast math only changes floats), which costs the GPU 7 more fused multiply-adds.
#ifdef __CUDACC__
#define EXTRA_FORCES_HOST_DEVICE __host__ __device__
#else
#define EXTRA_FORCES_HOST_DEVICE
#endif


// The forces beyond the bodies' Newtonian pulls as point masses: the 1PN field of relativistic
// bodies, the harmonics of oblate ones and the tides raised on bodies with a Love number, each
// acting on the other bodies with a reaction on the body itself, without softening
namespace ExtraForces {
struct Vec {
    double x, y, z;
};

EXTRA_FORCES_HOST_DEVICE inline Vec operator+(const Vec& a, const Vec& b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

EXTRA_FORCES_HOST_DEVICE inline Vec operator-(const Vec& a, const Vec& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

EXTRA_FORCES_HOST_DEVICE inline Vec operator*(double f, const Vec& a) {
    return {f * a.x, f * a.y, f * a.z};
}

EXTRA_FORCES_HOST_DEVICE inline double dot(const Vec& a, const Vec& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

EXTRA_FORCES_HOST_DEVICE inline Vec cross(const Vec& a, const Vec& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// 1 / sqrt(x), on the device by CUDA's rsqrt (within an ulp), without the division
EXTRA_FORCES_HOST_DEVICE inline double inv_sqrt(double x) {
#ifdef __CUDA_ARCH__
    return rsqrt(x);
#else
    return 1.0 / sqrt(x);
#endif
}

// The index of C_nm and S_nm (degree n >= 2, order 1 <= m <= n) among a source's tesseral
// coefficients: degree n's orders follow degree n - 1's
EXTRA_FORCES_HOST_DEVICE constexpr uint32_t tesseral_index(uint32_t n, uint32_t m) {
    return n * (n - 1) / 2 + m - 2;
}

// A body whose field is more than a point mass's: relativistic (its 1PN field acts on every
// strictly lighter body), oblate (its zonal harmonics act on every other body), with tesseral
// harmonics (in a frame that turns with it), tidal (every other body raises a tide on it, which
// pulls that body), or several of these. A body of mass m that gets an acceleration a from it
// pulls it back by -(m / mass) a, and turns its spin by -m r x a.
struct Source {
    uint64_t index;  // in the universe
    double mass;     // kg, > 0
    double inv_mass;
    double mu;  // G mass
    // Its fields are evaluated at distances of at least `floor`: its radius, or the softening
    // (which has a floor of its own), so that no term divides by zero
    double floor_sq, inv_floor;
    bool relativistic;
    uint32_t degree;  // of its highest nonzero zonal harmonic, 0 if it has none
    double radius;    // the harmonics' reference radius and the tides' radius (m)
    Vec pole;         // north, a unit vector
    double zonal[Constants::Simulation::ZONAL_DEGREE_MAX + 1];  // J_n, 0 for n < 2 and n > degree
    uint32_t tesseral_degree;  // of its highest nonzero tesseral harmonic (Tesseral), 0 if none
    // Its frame: the prime meridian at the start, normal to the pole then, the spin rate about the
    // pole (rad/s), and the frame's x and y axes at the time of the evaluation (orient())
    Vec prime_meridian;
    double spin_rate;
    Vec axis_x, axis_y;
    // Its tides: 3 k2 G R^5 (0 without), how long they lag behind their cause (s), and its spin's
    // angular velocity (rad/s), under which they lag
    double tide;
    double time_lag;
    Vec spin;
};

// A source's tesseral harmonics, C_nm and S_nm at tesseral_index(n, m), 0 beyond its tesseral
// degree: apart from the Source, which the passes copy, and only on the host
struct Tesseral {
    double c[Constants::Simulation::TESSERAL_COEFFICIENTS];
    double s[Constants::Simulation::TESSERAL_COEFFICIENTS];
};

// What bodies pull a source back with: the acceleration, and the torque about its center, which its
// spin takes if its pole precesses (0 otherwise)
struct Reaction {
    Vec acc;
    Vec torque;
};

// Turns a source's frame to `time` after the start: its prime meridian, made normal to its pole,
// which may have moved since (to first order in that motion, the frame then turns the least),
// turned about the pole by spin_rate * time
inline void orient(Source& source, double time) {
    const Vec meridian =
            source.prime_meridian - dot(source.prime_meridian, source.pole) * source.pole;
    const Vec x = inv_sqrt(dot(meridian, meridian)) * meridian;
    const double angle = source.spin_rate * time;
    source.axis_x = std::cos(angle) * x + std::sin(angle) * cross(source.pole, x);
    source.axis_y = cross(source.pole, source.axis_x);
}

// The test-particle 1PN acceleration of a body of mass m at r from a relativistic source, moving at
// v relative to it (harmonic coordinates, without the mass ratio's terms):
//     mu / (c^2 rho^3) [(4 mu / rho - |v|^2) r + 4 (r.v) v],    rho = max(|r|, floor)
// The velocity lags the positions by `lag`, and is brought to their time by the pair's Newtonian
// pull, of gravitational parameter mu_pair = G (m_k + m_i): the other bodies' pulls change it by a
// far smaller fraction. Velocities half a step behind would put energy into every orbit, a drift
// in proportion to the timestep; synchronized, what is left of it, from leaving out the term's own
// pull, is smaller in proportion to mu / (c^2 a): 5e-4 of it on an S2-like orbit (a 1000 AU,
// e 0.8), about 1e-7 for Mercury. When the extra forces kick every few steps, their own kicks lag
// by `extra_lag` more, which multiplies that drift by about the interval (S2-like orbits: 16 times
// at 16 steps): the velocity is brought forward by the term's own pull over it too, with the
// source's reaction, -(m / m_k) of it, from a first evaluation, which leaves the every-step drift.
EXTRA_FORCES_HOST_DEVICE inline Vec relativity(const Vec& r, const Vec& lagged_v, double m,
        const Source& source, double lag, double extra_lag) {
    constexpr double C = Constants::Simulation::SPEED_OF_LIGHT;
    constexpr double INV_C_SQ = 1.0 / (C * C);
    const double mu_pair = source.mu + Constants::Simulation::G * m;
    const double inv_rho = inv_sqrt(fmax(dot(r, r), source.floor_sq));
    const double inv_rho_cubed = inv_rho * inv_rho * inv_rho;
    const auto term = [&](const Vec& v) {
        return (source.mu * inv_rho_cubed * INV_C_SQ)
               * ((4.0 * source.mu * inv_rho - dot(v, v)) * r + (4.0 * dot(r, v)) * v);
    };
    const Vec v = lagged_v - (lag * mu_pair * inv_rho_cubed) * r;
    if (extra_lag == 0.0) {
        return term(v);
    }
    return term(v + (extra_lag * (1.0 + m * source.inv_mass)) * term(v));
}

// The acceleration of a body at r from an oblate body's zonal harmonics up to J_DEGREE (DEGREE at
// least the source's degree, whose coefficients beyond it are 0), the gradient of
// -mu / r sum_n J_n (R / r)^n P_n(s), with s = r_hat . pole:
//     -mu sum_n J_n R^n / rho^(n + 2) [P_n'(s) pole - (s P_n'(s) + (n + 1) P_n(s)) r_hat]
// with rho = max(|r|, floor): a body inside the radius feels the surface's field, and one at the
// center nothing. The Legendre polynomials and their derivatives come from
// (n + 1) P_(n+1) = (2n + 1) s P_n - n P_(n-1) and P_(n+1)' = P_(n-1)' + (2n + 1) P_n, which stay
// finite at the poles. In the equatorial plane s = 0, and the even harmonics' pulls lie in it
// exactly, while the odd ones' are along the pole.
template <uint32_t DEGREE>
EXTRA_FORCES_HOST_DEVICE inline Vec zonal(const Vec& r, const Source& source) {
    static_assert(DEGREE >= 2 && DEGREE <= Constants::Simulation::ZONAL_DEGREE_MAX);
    const double dist_sq = dot(r, r);
    // r_hat is 0 at the center
    const double inv_dist = inv_sqrt(fmax(dist_sq, Constants::Simulation::MIN_EPSILON_SQUARED));
    const double inv_rho = fmin(inv_dist, source.inv_floor);
    const Vec r_hat = inv_dist * r;
    const double s = dot(r_hat, source.pole);
    const double q = source.radius * inv_rho;  // at most 1, so its powers can't overflow
    double p_prev = 1.0, p = s;    // P_(n-1), P_n
    double dp_prev = 0.0, dp = 1.0;  // their derivatives
    double q_n = q;
    double along_pole = 0.0, along_r = 0.0;
    for (uint32_t n = 1; n < DEGREE; n++) {  // unrolled: DEGREE is a constant
        const double k = n;
        const double p_next = ((2.0 * k + 1.0) * s * p - k * p_prev) * (1.0 / (k + 1.0));
        const double dp_next = dp_prev + (2.0 * k + 1.0) * p;
        q_n *= q;
        const double j = source.zonal[n + 1] * q_n;
        along_pole += j * dp_next;
        along_r += j * (s * dp_next + (k + 2.0) * p_next);
        p_prev = p;
        p = p_next;
        dp_prev = dp;
        dp = dp_next;
    }
    const double f = dist_sq > 0.0 ? -source.mu * inv_rho * inv_rho : 0.0;
    return (f * along_pole) * source.pole - (f * along_r) * r_hat;
}

// zonal() up to the source's own degree, with the recursion unrolled for each
template <uint32_t DEGREE = Constants::Simulation::ZONAL_DEGREE_MAX>
EXTRA_FORCES_HOST_DEVICE inline Vec zonal_to_degree(const Vec& r, const Source& source) {
    if constexpr (DEGREE > 2) {
        if (source.degree < DEGREE) {
            return zonal_to_degree<DEGREE - 1>(r, source);
        }
    }
    return zonal<DEGREE>(r, source);
}

// The acceleration of a body at r from a source's tesseral harmonics up to degree DEGREE (at least
// the source's tesseral degree), the gradient of
//     mu / r sum_n sum_(m >= 1) (R / r)^n P_nm(sin phi) (C_nm cos(m lambda) + S_nm sin(m lambda))
// at the latitude phi and the longitude lambda (from axis_x towards axis_y) in the source's frame,
// from Cunningham's (1970) recursion of V_nm + i W_nm = (R / r)^(n + 1) P_nm(sin phi)
// e^(i m lambda) (Montenbruck & Gill 2000, 3.2.4), with no singularity at the poles. As in
// zonal(), a body inside the radius feels the surface's field (along r, at rho = max(|r|, floor)),
// and one at the center nothing. On the host only (see pull()), with its loops unrolled, so that
// the tables of V and W are registers and the pass's loop over the bodies vectorizes.
#ifndef __CUDACC__
template <uint32_t DEGREE>
[[gnu::always_inline]] inline Vec tesseral(const Vec& r, const Source& source,
        const Tesseral& harmonics) {
    static_assert(DEGREE >= 2 && DEGREE <= Constants::Simulation::TESSERAL_DEGREE_MAX);
    constexpr uint32_t N = DEGREE + 2;  // V and W to degree DEGREE + 1
    const double dist_sq = dot(r, r);
    const double inv_dist = inv_sqrt(fmax(dist_sq, Constants::Simulation::MIN_EPSILON_SQUARED));
    const double q = source.radius * fmin(inv_dist, source.inv_floor);  // at most 1
    // The direction in the source's frame, times R / rho, and (R / rho)^2
    const double x = q * inv_dist * dot(r, source.axis_x);
    const double y = q * inv_dist * dot(r, source.axis_y);
    const double z = q * inv_dist * dot(r, source.pole);
    const double q_sq = q * q;
    double v[N][N] = {}, w[N][N] = {};
    v[0][0] = q;
#pragma GCC unroll 16
    for (uint32_t m = 0; m < N; m++) {
        if (m > 0) {
            v[m][m] = (2.0 * m - 1.0) * (x * v[m - 1][m - 1] - y * w[m - 1][m - 1]);
            w[m][m] = (2.0 * m - 1.0) * (x * w[m - 1][m - 1] + y * v[m - 1][m - 1]);
        }
        if (m + 1 < N) {
            v[m + 1][m] = (2.0 * m + 1.0) * z * v[m][m];
            w[m + 1][m] = (2.0 * m + 1.0) * z * w[m][m];
        }
#pragma GCC unroll 16
        for (uint32_t n = m + 2; n < N; n++) {
            const double a = 2.0 * n - 1.0, b = n + m - 1.0, inv = 1.0 / (n - m);
            v[n][m] = (a * z * v[n - 1][m] - b * q_sq * v[n - 2][m]) * inv;
            w[n][m] = (a * z * w[n - 1][m] - b * q_sq * w[n - 2][m]) * inv;
        }
    }
    double a_x = 0.0, a_y = 0.0, a_z = 0.0;  // in the source's frame, in units of mu / R^2
#pragma GCC unroll 16
    for (uint32_t n = 2; n <= DEGREE; n++) {
#pragma GCC unroll 16
        for (uint32_t m = 1; m <= n; m++) {
            const double c = harmonics.c[tesseral_index(n, m)];
            const double s = harmonics.s[tesseral_index(n, m)];
            const double f = (n - m + 2.0) * (n - m + 1.0);
            a_x += 0.5 * (f * (c * v[n + 1][m - 1] + s * w[n + 1][m - 1])
                                 - c * v[n + 1][m + 1] - s * w[n + 1][m + 1]);
            a_y += 0.5 * (f * (s * v[n + 1][m - 1] - c * w[n + 1][m - 1])
                                 + s * v[n + 1][m + 1] - c * w[n + 1][m + 1]);
            a_z -= (n - m + 1.0) * (c * v[n + 1][m] + s * w[n + 1][m]);
        }
    }
    const double f = dist_sq > 0.0 ? source.mu / (source.radius * source.radius) : 0.0;
    return (f * a_x) * source.axis_x + (f * a_y) * source.axis_y + (f * a_z) * source.pole;
}
#endif

// The acceleration of a body of mass m at r from a tidal source, moving at v relative to it, from
// the tide that it raises on the source: in the constant time lag model (Mignard 1979), the
// quadrupole that its position raised `time_lag` before, as the source turned under it at its
// spin's angular velocity, to first order in the lag:
//     -3 k2 G m R^5 / rho^8 [r + (time_lag / rho^2) (2 (r.v) r + |r|^2 (r x spin + v))]
// with rho = max(|r|, floor). Ahead of the body (the source spins faster than the body goes round),
// the tide pulls it forwards and its orbit grows, behind it backwards: 6 k2 time_lag (m / M)
// (R / a)^5 n a (spin - n) on a circular equatorial orbit. Velocities lagging by `lag` are brought
// to the positions' time by the pair's Newtonian pull, as in relativity(): the tide's own pull is
// far too small to matter there.
EXTRA_FORCES_HOST_DEVICE inline Vec tide(const Vec& r, const Vec& lagged_v, double m,
        const Source& source, double lag) {
    const double mu_pair = source.mu + Constants::Simulation::G * m;
    const double inv_rho = inv_sqrt(fmax(dot(r, r), source.floor_sq));
    const double inv_rho_sq = inv_rho * inv_rho;
    const Vec v = lagged_v - (lag * mu_pair * inv_rho_sq * inv_rho) * r;
    const double inv_rho_4 = inv_rho_sq * inv_rho_sq;
    const double f = -source.tide * m * inv_rho_4 * inv_rho_4;
    const double delay = source.time_lag * inv_rho_sq;
    return f * (r + delay * ((2.0 * dot(r, v)) * r + dot(r, r) * (cross(r, source.spin) + v)));
}

// Everything that a source pulls a body of mass m with, at r from it and moving at v relative to
// it (see relativity() for the lags): the sum of its terms, as the GPU's pass evaluates them body
// by body. The host's pass evaluates them term by term, in loops over the bodies that vectorize.
// The tesseral harmonics and the tides aren't among them: the frames that the harmonics turn with
// and the spins that take the torques are on the host, and with the tides the GPU's pass took 94
// registers instead of 76 (2 blocks of 256 threads per SM instead of 3), so the CPU algorithms
// alone take them.
EXTRA_FORCES_HOST_DEVICE inline Vec pull(const Source& source, const Vec& r, const Vec& v,
        double m, double lag, double extra_lag) {
    Vec a{0.0, 0.0, 0.0};
    if (source.relativistic && m < source.mass) {
        a = relativity(r, v, m, source, lag, extra_lag);
    }
    if (source.degree > 0) {
        a = a + zonal_to_degree(r, source);
    }
    return a;
}
}  // namespace ExtraForces
