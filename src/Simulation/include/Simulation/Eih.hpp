#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "Constants/Constants.hpp"


// The Einstein-Infeld-Hoffmann equations: the first post-Newtonian accelerations of bodies that
// all pull each other relativistically, in harmonic coordinates (Newhall, Standish & Williams
// 1983, with beta = gamma = 1, as JPL's ephemerides integrate them), with r_ij = |x_j - x_i|,
// d = x_j - x_i, mu_j = G m_j and the Newtonian potentials phi_i = sum_(k != i) mu_k / r_ik and
// accelerations a_j:
//     a_i = 1/c^2 sum_(j != i) mu_j { d / r_ij^3 [-4 phi_i - phi_j + v_i^2 + 2 v_j^2 - 4 v_i.v_j
//               - 3/2 (d.v_j / r_ij)^2 + 1/2 d.a_j]
//           + (-d).(4 v_i - 3 v_j) (v_i - v_j) / r_ij^3 + 7/2 a_j / r_ij }
// A massless body around a single body at rest feels the test-particle term of
// ExtraForces::relativity(), and two bodies of any masses precess by 6 pi G (m_1 + m_2) /
// (c^2 a (1 - e^2)) an orbit. They conserve the energy, momentum and angular momentum of the EIH
// Lagrangian (Landau & Lifshitz, 106.17) to first order in 1/c^2, not the Newtonian ones. The
// loops run over every body for each, which keeps them free of stores, and vectorize; a body and
// those in the same place as it are left out by their distance, 0, and distances have a floor.
namespace Eih {
// The bodies, as arrays that the loops read contiguously
struct Arrays {
    std::vector<double> x, y, z;     // positions
    std::vector<double> vx, vy, vz;  // velocities, at the positions' time
    std::vector<double> v_sq;
    std::vector<double> mu;          // G m
    std::vector<double> ax, ay, az;  // Newtonian accelerations
    std::vector<double> phi;         // Newtonian potentials
    std::vector<double> out_x, out_y, out_z;  // the 1PN accelerations

    explicit Arrays(uint64_t n = 0)
            : x(n), y(n), z(n), vx(n), vy(n), vz(n), v_sq(n), mu(n), ax(n), ay(n), az(n), phi(n),
              out_x(n), out_y(n), out_z(n) {}
};

// Sets every body's Newtonian acceleration and potential from the positions and gravitational
// parameters, unsoftened, at distances of at least sqrt(floor_sq)
inline void newtonian(Arrays& b, double floor_sq) {
    const uint64_t n = b.x.size();
    const double* const x = b.x.data();
    const double* const y = b.y.data();
    const double* const z = b.z.data();
    const double* const mu = b.mu.data();
    for (uint64_t i = 0; i < n; i++) {
        double ax = 0.0, ay = 0.0, az = 0.0, phi = 0.0;
        for (uint64_t j = 0; j < n; j++) {
            const double dx = x[j] - x[i], dy = y[j] - y[i], dz = z[j] - z[i];
            const double dist_sq = dx * dx + dy * dy + dz * dz;
            const double m = dist_sq > 0.0 ? mu[j] : 0.0;  // not the body itself
            const double inv_r = 1.0 / std::sqrt(std::max(dist_sq, floor_sq));
            const double f = m * inv_r * inv_r * inv_r;
            ax += f * dx;
            ay += f * dy;
            az += f * dz;
            phi += m * inv_r;
        }
        b.ax[i] = ax;
        b.ay[i] = ay;
        b.az[i] = az;
        b.phi[i] = phi;
    }
}

// Sets out_x, out_y and out_z to the 1PN accelerations, from the positions, the velocities and
// their squares, and the Newtonian accelerations and potentials
inline void post_newtonian(Arrays& b, double floor_sq) {
    constexpr double C = Constants::Simulation::SPEED_OF_LIGHT;
    constexpr double INV_C_SQ = 1.0 / (C * C);
    const uint64_t n = b.x.size();
    const double* const x = b.x.data();
    const double* const y = b.y.data();
    const double* const z = b.z.data();
    const double* const vx = b.vx.data();
    const double* const vy = b.vy.data();
    const double* const vz = b.vz.data();
    const double* const v_sq = b.v_sq.data();
    const double* const mu = b.mu.data();
    const double* const ax = b.ax.data();
    const double* const ay = b.ay.data();
    const double* const az = b.az.data();
    const double* const phi = b.phi.data();
    for (uint64_t i = 0; i < n; i++) {
        const double own = v_sq[i] - 4.0 * phi[i];
        double sum_x = 0.0, sum_y = 0.0, sum_z = 0.0;
        for (uint64_t j = 0; j < n; j++) {
            const double dx = x[j] - x[i], dy = y[j] - y[i], dz = z[j] - z[i];
            const double dist_sq = dx * dx + dy * dy + dz * dz;
            const double m = dist_sq > 0.0 ? mu[j] : 0.0;  // not the body itself
            const double inv_r = 1.0 / std::sqrt(std::max(dist_sq, floor_sq));
            const double inv_r_sq = inv_r * inv_r;
            const double d_vi = dx * vx[i] + dy * vy[i] + dz * vz[i];
            const double d_vj = dx * vx[j] + dy * vy[j] + dz * vz[j];
            const double vi_vj = vx[i] * vx[j] + vy[i] * vy[j] + vz[i] * vz[j];
            const double d_aj = dx * ax[j] + dy * ay[j] + dz * az[j];
            const double f = m * inv_r * inv_r_sq;
            const double radial = f
                                  * (own - phi[j] + 2.0 * v_sq[j] - 4.0 * vi_vj
                                          - 1.5 * d_vj * d_vj * inv_r_sq + 0.5 * d_aj);
            const double along = f * (3.0 * d_vj - 4.0 * d_vi);  // -d.(4 v_i - 3 v_j)
            const double source = 3.5 * m * inv_r;
            sum_x += radial * dx + along * (vx[i] - vx[j]) + source * ax[j];
            sum_y += radial * dy + along * (vy[i] - vy[j]) + source * ay[j];
            sum_z += radial * dz + along * (vz[i] - vz[j]) + source * az[j];
        }
        b.out_x[i] = INV_C_SQ * sum_x;
        b.out_y[i] = INV_C_SQ * sum_y;
        b.out_z[i] = INV_C_SQ * sum_z;
    }
}
}  // namespace Eih
