#include "Simulation/AllPairs.hpp"

#include <cmath>


namespace {
// Kicks the bodies by the pull of every pair, computed once for both. The arrays must not overlap,
// which the loop needs to be told to vectorize.
void kick_pairs(uint64_t n, const double* __restrict__ x, const double* __restrict__ y,
        const double* __restrict__ z, const double* __restrict__ mass, double* __restrict__ vel_x,
        double* __restrict__ vel_y, double* __restrict__ vel_z, double epsilon_squared,
        double kick) {
    for (uint64_t i = 0; i < n; i++) {
        double acc_x = 0.0, acc_y = 0.0, acc_z = 0.0;
        const double mass_kick = mass[i] * kick;
        for (uint64_t j = i + 1; j < n; j++) {
            const double dx = x[j] - x[i], dy = y[j] - y[i], dz = z[j] - z[i];
            const double softened_dist_sq = dx * dx + dy * dy + dz * dz + epsilon_squared;
            const double f = Constants::Simulation::G
                             / (softened_dist_sq * std::sqrt(softened_dist_sq));
            acc_x += f * dx * mass[j];
            acc_y += f * dy * mass[j];
            acc_z += f * dz * mass[j];
            vel_x[j] -= f * dx * mass_kick;
            vel_y[j] -= f * dy * mass_kick;
            vel_z[j] -= f * dz * mass_kick;
        }
        vel_x[i] += acc_x * kick;
        vel_y[i] += acc_y * kick;
        vel_z[i] += acc_z * kick;
    }
}
}  // namespace


AllPairsSim::AllPairsSim(const Config::Simulation& sim_cfg, Bodies& bodies,
        const std::vector<Config::IndexedBodyData>& body_data)
        : Simulation(sim_cfg, bodies, body_data), x(bodies.n), y(bodies.n), z(bodies.n),
          vel_x(bodies.n), vel_y(bodies.n), vel_z(bodies.n), mass(bodies.n),
          extra_acc(extra_sources.empty() ? 0 : bodies.n),
          extra_reactions(extra_sources.size()) {}

AllPairsSim::~AllPairsSim() {
    if (get_state() == State::RUNNING) {
        pause();
    }
}

void AllPairsSim::on_run() {
    for (uint64_t i = 0; i < bodies.n; i++) {
        x[i] = bodies.pos(i).x;
        y[i] = bodies.pos(i).y;
        z[i] = bodies.pos(i).z;
        vel_x[i] = bodies.vel(i).x;
        vel_y[i] = bodies.vel(i).y;
        vel_z[i] = bodies.vel(i).z;
        mass[i] = bodies.mass(i);
    }
}

void AllPairsSim::step(double kick, double drift, double extra_kick) {
    if (extra_kick != 0.0) {
        kick_extra(extra_kick);
    }
    kick_pairs(bodies.n, x.data(), y.data(), z.data(), mass.data(), vel_x.data(), vel_y.data(),
            vel_z.data(), epsilon_squared, kick);
    for (uint64_t i = 0; i < bodies.n; i++) {
        x[i] += vel_x[i] * drift;
        y[i] += vel_y[i] * drift;
        z[i] += vel_z[i] * drift;
        bodies.pos(i) = {x[i], y[i], z[i]};
        bodies.vel(i) = {vel_x[i], vel_y[i], vel_z[i]};
    }
}

// The extra forces come from `bodies`, which holds the arrays' positions and velocities until the
// step has kicked and drifted them
void AllPairsSim::kick_extra(double kick) {
    if (!extra_forces_known()) {
        extra_accelerations(0, bodies.n, extra_acc.data(), extra_reactions.data());
        add_extra_reactions(extra_acc.data(), extra_reactions.data(), 1);
    }
    for (uint64_t i = 0; i < bodies.n; i++) {
        vel_x[i] += extra_acc[i].x * kick;
        vel_y[i] += extra_acc[i].y * kick;
        vel_z[i] += extra_acc[i].z * kick;
    }
}
