#pragma once

#include <algorithm>
#include <optional>

#include "Constants/Constants.hpp"


// The timestep as the keys change it: TIMESTEP_CHANGE_FACTOR times longer or shorter a press,
// within TIMESTEP_RANGE. A scenario's largest timestep, beyond which its tightest orbits break
// (the generator's `timestep_max_s`), stops it too.
namespace Timestep {
// A press longer than `timestep_s`, up to the range's end and `max_s`, if the scenario has one:
// a timestep already beyond it stays as it is
inline double longer(double timestep_s, std::optional<double> max_s) {
    using namespace Constants::Simulation;
    const double longest =
            std::max(timestep_s, std::min(max_s.value_or(TIMESTEP_RANGE.second),
                                         TIMESTEP_RANGE.second));
    return std::min(timestep_s * TIMESTEP_CHANGE_FACTOR, longest);
}

// A press shorter than `timestep_s`, down to the range's start
inline double shorter(double timestep_s) {
    using namespace Constants::Simulation;
    return std::max(timestep_s / TIMESTEP_CHANGE_FACTOR, TIMESTEP_RANGE.first);
}
}  // namespace Timestep
