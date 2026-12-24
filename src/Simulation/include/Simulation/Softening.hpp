#pragma once

#include "Body/Body.hpp"
#include "Config/Config.hpp"
#include "Constants/Constants.hpp"


// The Plummer softening length (m) of a simulation of `bodies`: the config's, or its factor times
// the bodies' mean distance from each other as they are now. That is over every pair or, where the
// bodies' number squared is above `max_samples`, over as many random pairs, the same in every run.
double plummer_softening(const Bodies& bodies, const Config::Simulation& sim_cfg,
        double max_samples = Constants::Simulation::MAX_PAIRWISE_SOFTENING_COMPUTATIONS);
