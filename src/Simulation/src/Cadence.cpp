#include "Simulation/Cadence.hpp"

#include <utility>


Cadence::Cadence(uint32_t interval) : interval(interval) {}

Cadence::Kick Cadence::step(double kick, double velocity_lag, double timestep, bool step_start) {
    Kick extra;
    if (interval == 1) {
        extra.kick = kick;
    }
    else if (interval > 1 && step_start) {
        extra.lag = elapsed - opened - velocity_lag;
        extra.kick = -std::exchange(synchronized, 0.0);
        if (steps == 0) {
            const double opening = 0.5 * interval * timestep;
            extra.kick += elapsed - opened + opening;
            opened = opening;
            elapsed = 0.0;
        }
        steps = (steps + 1) % interval;
        elapsed += timestep;
    }
    // Within a block a step only takes a synchronization's kick back, by known accelerations: one
    // that evaluates them opens a block
    extra.evaluate = !std::exchange(known, false) && extra.kick != 0.0;
    extra.opens_block = extra.evaluate;
    return extra;
}

// The part of the block that elapsed, less the kick ahead of it: negative before the block's middle
Cadence::Kick Cadence::synchronize(double velocity_lag) {
    Kick extra;
    if (interval == 1) {
        extra.kick = velocity_lag;
    }
    else if (interval > 1) {
        extra.lag = elapsed - opened - velocity_lag;
        synchronized = elapsed - opened;
        extra.kick = synchronized;
    }
    extra.evaluate = known = extra.kick != 0.0;
    extra.opens_block = extra.evaluate && steps == 0;
    return extra;
}
