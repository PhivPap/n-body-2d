#pragma once

#include <vector>

#include "Simulation/Simulation.hpp"


// Every pair of bodies, once. The force loop runs on a copy of the bodies as arrays of their
// coordinates, which it reads and writes contiguously: gathering them from `bodies`' 3D vectors
// ran it at half the speed from 300 bodies on, and at two thirds on the Solar System. The copy is
// made from `bodies` whenever the simulation runs, and `bodies` is updated after every step.
class AllPairsSim : public Simulation {
public:
    AllPairsSim(const Config::Simulation& sim_cfg, Bodies& bodies,
            const std::vector<Config::IndexedBodyData>& body_data);
    ~AllPairsSim() override;

private:
    std::vector<double> x, y, z, vel_x, vel_y, vel_z, mass;
    // The extra forces' accelerations of the bodies and reactions on their sources, if any, and
    // the velocities' changes in a step that kicks by them
    std::vector<sf::Vector3<double>> extra_acc;
    std::vector<ExtraForces::Reaction> extra_reactions;
    std::vector<double> dv_x, dv_y, dv_z;

    void on_run() override;
    void step(double kick, double drift, const Cadence::Kick& extra) override;
    // Kicks the velocities by the accelerations times `kick` and the extra forces' times
    // `extra_kick`, summed before the velocities take them
    void kick_with_extra(double kick, double extra_kick);
};
