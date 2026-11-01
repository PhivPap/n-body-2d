#pragma once

#include <vector>

#include "Simulation/Simulation.hpp"


// Every pair of bodies, once. The force loop runs on a copy of the bodies as arrays of their
// coordinates, which it reads and writes contiguously: gathering them from `bodies`' 3D vectors
// ran it at half the speed from 300 bodies on, and at two thirds on the Solar System. The copy is
// made from `bodies` whenever the simulation runs, and `bodies` is updated after every step.
class AllPairsSim : public Simulation {
public:
    AllPairsSim(const Config::Simulation& sim_cfg, Bodies& bodies);
    ~AllPairsSim() override;

private:
    std::vector<double> x, y, z, vel_x, vel_y, vel_z, mass;

    void on_run() override;
    void step(double kick, double drift) override;
};
