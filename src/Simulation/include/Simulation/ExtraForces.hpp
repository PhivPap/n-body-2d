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
// bodies and the zonal harmonics of oblate ones, each acting on the other bodies with a reaction
// on the body itself, without softening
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

// 1 / sqrt(x), on the device by CUDA's rsqrt (within an ulp), without the division
EXTRA_FORCES_HOST_DEVICE inline double inv_sqrt(double x) {
#ifdef __CUDA_ARCH__
    return rsqrt(x);
#else
    return 1.0 / sqrt(x);
#endif
}

// A body whose field is more than a point mass's: relativistic (its 1PN field acts on every
// strictly lighter body), oblate (its zonal harmonics act on every other body), or both. A body
// of mass m that gets an acceleration a from it pulls it back by -(m / mass) a.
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
    double radius;    // the harmonics' reference radius (m)
    Vec pole;         // north, a unit vector
    double zonal[Constants::Simulation::ZONAL_DEGREE_MAX + 1];  // J_n, 0 for n < 2 and n > degree
};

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
// mu / r sum_n J_n (R / r)^n P_n(s), with s = r_hat . pole:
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

// Everything that a source pulls a body of mass m with, at r from it and moving at v relative to
// it (see relativity() for the lags): the sum of its terms, as the GPU's pass evaluates them body
// by body. The host's pass evaluates them term by term, in loops over the bodies that vectorize.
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
