#pragma once

#include <cstdint>


// When the extra forces kick, and by how much: an impulse splitting. They are evaluated at the
// start of every block of `interval` steps, kick by half the block's steps' worth then and by the
// rest at its end, fused with the next block's first half; at an interval of 1 that is with every
// Newtonian kick, the fourth-order integrator's sub-steps' too. A block's kicks add up to its
// duration, whatever the timesteps. A synchronization kicks by the part of the block that has
// elapsed, which the next step takes back with the same accelerations: the block goes on, and a
// paused run only differs from an uninterrupted one by rounding.
class Cadence {
public:
    // What the extra forces do in a (sub-)step
    struct Kick {
        // The velocities change by their accelerations times this: 0 if they don't kick
        double kick = 0.0;
        // Whether those are evaluated first, at the positions where the (sub-)step starts. If not,
        // they are the last evaluation's, by a synchronization at the same positions: those that
        // the step would have had without it. Evaluated again, they would take the synchronized
        // velocities, so that the run would depend on its pauses.
        bool evaluate = false;
        // Whether that evaluation opens a block: a synchronization's within one doesn't
        bool opens_block = false;
        // At the evaluation, how much further behind the positions than their Newtonian share the
        // extra forces' share of the velocities is: 0 if they kick every step
        double lag = 0.0;
    };

    // `interval`: the steps of a block, or 0 without extra forces, which then never kick
    explicit Cadence(uint32_t interval);
    // In the next (sub-)step, whose Newtonian kick is `kick`, from velocities `velocity_lag` behind
    // the positions. With `step_start` it is the first of a step of `timestep`, and the blocks
    // count one more.
    Kick step(double kick, double velocity_lag, double timestep, bool step_start);
    // In the closing kick by `velocity_lag`, which synchronizes the velocities with the positions
    // after a step
    Kick synchronize(double velocity_lag);

private:
    const uint32_t interval;
    // The block since its evaluation: its steps so far, their duration, and the kick ahead of them
    // given then
    uint32_t steps = 0;
    double elapsed = 0.0;
    double opened = 0.0;
    double synchronized = 0.0;  // the last synchronization's kick, which the next step takes back
    bool known = false;         // whether that synchronization evaluated the accelerations
};
