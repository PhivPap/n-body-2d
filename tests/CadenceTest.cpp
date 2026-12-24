#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

#include "Check.hpp"
#include "Simulation/Cadence.hpp"


namespace {
// The integrators' sub-steps, as Simulation::simulate() takes them
const double W1 = 1.0 / (2.0 - std::cbrt(2.0));
const std::vector<double> LEAPFROG = {1.0}, FOURTH_ORDER = {W1, 1.0 - 2.0 * W1, W1};

// An evaluation of the extra forces: the time of the positions, the sum of the kicks by its
// accelerations, how far behind the positions the extra kicks before it are, and whether it opened
// a block
struct Evaluation {
    double time;
    double kick;
    double lag;
    bool opens_block;
};

// A run without bodies, which takes its extra kicks from the cadence as Simulation::simulate() does
struct Run {
    Cadence cadence;
    std::vector<double> sub_steps;
    double velocity_lag = 0.0;
    double time = 0.0;    // of the positions
    double kicked = 0.0;  // the sum of the extra kicks
    std::vector<Evaluation> evaluations{};

    void step(double timestep) {
        for (size_t k = 0; k < sub_steps.size(); k++) {
            const double drift = sub_steps[k] * timestep;
            const double kick = velocity_lag + 0.5 * drift;
            take(cadence.step(kick, velocity_lag, timestep, k == 0));
            velocity_lag = 0.5 * drift;
            time += drift;
        }
    }

    void synchronize() {
        take(cadence.synchronize(velocity_lag));
        velocity_lag = 0.0;
    }

    void take(const Cadence::Kick& extra) {
        if (extra.evaluate) {
            evaluations.push_back({time, 0.0, velocity_lag + extra.lag, extra.opens_block});
        }
        // Whether evaluated now or before, the accelerations are those at the positions
        if (extra.kick != 0.0) {
            CHECK(!evaluations.empty() && evaluations.back().time == time);
            evaluations.back().kick += extra.kick;
        }
        CHECK(extra.kick != 0.0 || !extra.evaluate);
        CHECK(extra.evaluate || !extra.opens_block);
        kicked += extra.kick;
    }
};

// The evaluations whose accelerations changed the velocities by more than `tolerance` in the end
std::vector<Evaluation> lasting(const std::vector<Evaluation>& evaluations, double tolerance) {
    std::vector<Evaluation> kept;
    for (const Evaluation& evaluation : evaluations) {
        if (std::abs(evaluation.kick) > tolerance) {
            kept.push_back(evaluation);
        }
    }
    return kept;
}

bool same(const std::vector<Evaluation>& a, const std::vector<Evaluation>& b, double tolerance) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); i++) {
        if (a[i].time != b[i].time || std::abs(a[i].kick - b[i].kick) > tolerance
                || std::abs(a[i].lag - b[i].lag) > tolerance
                || a[i].opens_block != b[i].opens_block) {
            return false;
        }
    }
    return true;
}

// Without extra forces nothing kicks
void test_none() {
    Cadence cadence(0);
    for (const Cadence::Kick& extra : {cadence.step(0.5, 0.0, 1.0, true),
                 cadence.step(1.0, 0.5, 1.0, true), cadence.synchronize(0.5),
                 cadence.step(0.5, 0.0, 1.0, true)}) {
        CHECK(extra.kick == 0.0 && !extra.evaluate);
    }
}

// At an interval of 1 the extra kick is the Newtonian one, in every sub-step, those that go back in
// time too, by accelerations evaluated there, from velocities that lag no further
void test_every_step() {
    for (const std::vector<double>& sub_steps : {LEAPFROG, FOURTH_ORDER}) {
        Cadence cadence(1);
        double velocity_lag = 0.0;
        for (const double timestep : {1.0, 1.0, 0.3, 7.0}) {
            for (size_t k = 0; k < sub_steps.size(); k++) {
                const double drift = sub_steps[k] * timestep;
                const double kick = velocity_lag + 0.5 * drift;
                const Cadence::Kick extra = cadence.step(kick, velocity_lag, timestep, k == 0);
                CHECK(extra.kick == kick && extra.evaluate && extra.opens_block);
                CHECK(extra.lag == 0.0);
                velocity_lag = 0.5 * drift;
            }
        }
        // A synchronization's too, whose accelerations the next sub-step takes, and no other
        const Cadence::Kick closing = cadence.synchronize(velocity_lag);
        CHECK(closing.kick == velocity_lag && closing.evaluate && closing.opens_block);
        CHECK(closing.lag == 0.0);
        const Cadence::Kick next = cadence.step(0.5, 0.0, 1.0, true);
        CHECK(next.kick == 0.5 && !next.evaluate);
        CHECK(cadence.step(1.0, 0.5, 1.0, sub_steps.size() == 1).evaluate);
    }
}

// A block of 4 steps by hand, whose timestep changes in its middle: 1, 1, 3, 3 s, then 3 s
void test_block() {
    Run run{Cadence(4), LEAPFROG};
    for (const double timestep : {1.0, 1.0, 3.0, 3.0, 3.0}) {
        run.step(timestep);
    }
    // Half a block of 1 s steps at the start. At the end, 8 s later, the other 6 s, which the extra
    // kicks lag by, and half a block of 3 s steps.
    CHECK(same(run.evaluations, {{0.0, 2.0, 0.0, true}, {8.0, 12.0, 6.0, true}}, 0.0));

    // Synchronized after each step: by the time that elapsed less the 2 s kicked ahead of it, so
    // back in time at first, and not at all in the middle. The extra kicks lag by as much, the
    // Newtonian ones by half a step of it.
    const double kicks[] = {-1.0, 0.0, 3.0, 6.0}, lags[] = {-1.5, 0.0, 1.5, 4.5};
    for (int steps = 1; steps <= 4; steps++) {
        Cadence cadence(4);
        double velocity_lag = 0.0;
        for (int k = 0; k < steps; k++) {
            const double timestep = k < 2 ? 1.0 : 3.0;
            cadence.step(velocity_lag + 0.5 * timestep, velocity_lag, timestep, true);
            velocity_lag = 0.5 * timestep;
        }
        const Cadence::Kick closing = cadence.synchronize(velocity_lag);
        CHECK(closing.kick == kicks[steps - 1]);
        CHECK(closing.evaluate == (steps != 2));
        CHECK(!closing.evaluate || closing.lag == lags[steps - 1]);
        CHECK(closing.opens_block == (steps == 4));
        // Taken back by the next step, which in the end opens the next block
        const Cadence::Kick next = cadence.step(1.5, 0.0, 3.0, true);
        CHECK(next.kick == (steps == 4 ? 6.0 : -kicks[steps - 1]) && !next.evaluate);
    }
}

// The kicks of every block add up to its duration, whatever its timesteps and the integrator, and
// so those of a run to its time once it is synchronized: they come at the blocks' starts only
void test_sums() {
    std::mt19937_64 rng(3);
    std::uniform_real_distribution<double> timestep(0.1, 3.0);
    for (const std::vector<double>& sub_steps : {LEAPFROG, FOURTH_ORDER}) {
        for (const uint32_t interval : {1u, 2u, 3u, 16u, 1000u}) {
            Run run{Cadence(interval), sub_steps};
            std::vector<double> starts;
            for (uint32_t step = 0; step < 5 * interval; step++) {
                if (step % interval == 0) {
                    starts.push_back(run.time);
                }
                run.step(timestep(rng));
            }
            std::vector<double> evaluated;
            for (const Evaluation& evaluation : run.evaluations) {
                evaluated.push_back(evaluation.time);
            }
            CHECK(interval == 1 || evaluated == starts);
            CHECK(run.evaluations.size() == (interval == 1 ? 5 * sub_steps.size() : 5));
            run.synchronize();
            CHECK_NEAR(run.kicked, run.time, 1e-14 * run.time);

            // Block by block: the opening kick, and the synchronization's at its end
            Run blocks{Cadence(interval), sub_steps};
            for (int block = 0; block < 5; block++) {
                const double time = blocks.time, kicked = blocks.kicked;
                for (uint32_t step = 0; step < interval; step++) {
                    blocks.step(timestep(rng));
                }
                blocks.synchronize();
                CHECK_NEAR(blocks.kicked - kicked, blocks.time - time, 1e-14 * blocks.time);
            }
        }
    }
}

// Synchronizations change nothing after them, wherever they are and however many: the velocities
// take as much of the accelerations at the same positions, evaluated from velocities that lag as
// much, as without. Every choice of steps in three blocks of 4 to synchronize after, with whole
// timesteps, whose arithmetic is exact, and the fourth-order integrator's, to rounding. The second
// block lasts as long as its opening kick: synchronized at its end, there is nothing left to kick.
void test_synchronizations() {
    constexpr uint32_t STEPS = 12;
    const double timesteps[STEPS] = {1, 1, 3, 2, 3, 1, 1, 1, 5, 1, 1, 4};
    for (const std::vector<double>& sub_steps : {LEAPFROG, FOURTH_ORDER}) {
        const double tolerance = sub_steps.size() == 1 ? 0.0 : 1e-13;
        for (const uint32_t interval : {1u, 3u, 4u, 16u}) {
            const auto run = [&](uint32_t synchronizations) {
                Run run{Cadence(interval), sub_steps};
                for (uint32_t step = 0; step < STEPS; step++) {
                    run.step(timesteps[step]);
                    if (synchronizations >> step & 1) {
                        run.synchronize();
                        CHECK_NEAR(run.kicked, run.time, tolerance);  // to the positions' time
                    }
                }
                run.step(1.0);
                return run;
            };
            const Run uninterrupted = run(0);
            bool all_same = true;
            for (uint32_t synchronizations = 1; synchronizations < 1u << STEPS;
                    synchronizations++) {
                const Run interrupted = run(synchronizations);
                all_same &= interrupted.time == uninterrupted.time
                            && std::abs(interrupted.kicked - uninterrupted.kicked) <= tolerance
                            && same(lasting(interrupted.evaluations, tolerance),
                                    uninterrupted.evaluations, tolerance);
            }
            CHECK(all_same);
        }
    }
}

// The fourth-order integrator's sub-steps: every few steps, only a block's first one kicks
void test_sub_steps() {
    Cadence cadence(2);
    double velocity_lag = 0.0;
    for (int step = 0; step < 6; step++) {
        for (size_t k = 0; k < FOURTH_ORDER.size(); k++) {
            const double drift = FOURTH_ORDER[k] * 2.0;
            const Cadence::Kick extra =
                    cadence.step(velocity_lag + 0.5 * drift, velocity_lag, 2.0, k == 0);
            const bool opens = step % 2 == 0 && k == 0;
            CHECK(extra.evaluate == opens && extra.opens_block == opens);
            // Half a block of 2 s steps at first, then whole ones
            CHECK(extra.kick == (!opens ? 0.0 : step == 0 ? 2.0 : 4.0));
            // Behind by the closing half of the block less the last sub-step's half
            CHECK(!opens || step == 0 || std::abs(extra.lag - (2.0 - FOURTH_ORDER[2])) < 1e-15);
            velocity_lag = 0.5 * drift;
        }
    }
}
}  // namespace


int main() {
    test_none();
    test_every_step();
    test_block();
    test_sums();
    test_synchronizations();
    test_sub_steps();
    return Check::result();
}
