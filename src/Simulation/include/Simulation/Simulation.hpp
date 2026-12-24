#pragma once

#include <atomic>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "Body/Body.hpp"
#include "BufferedMeanCalculator/BufferedMeanCalculator.hpp"
#include "Config/Config.hpp"
#include "Constants/Constants.hpp"
#include "RLCaller/RLCaller.hpp"
#include "Simulation/Cadence.hpp"
#include "Simulation/ExtraForceModel.hpp"
#include "StopWatch/StopWatch.hpp"

class Simulation {
public:
    enum class State : bool { PAUSED, RUNNING };

    struct Stats {
        uint64_t iteration = 0;
        float ips = 0.0;
        double real_elapsed_s = 0;
        double simulated_elapsed_s = 0;
    };

    // `body_data`: the entries of the config's Bodies section, by body index, of which the realism
    // options take what they model
    Simulation(const Config::Simulation& sim_cfg, Bodies& bodies,
            const std::vector<Config::IndexedBodyData>& body_data);
    virtual ~Simulation();
    State get_state();
    Stats get_stats();
    // True once the simulation ran all its iterations or failed
    bool is_finished() const;
    void run();
    void pause();
    // In step with whoever draws, records or tests it: the simulation goes no further than the
    // iteration `target` (or the one it is at, if that is later), where it waits, still running,
    // for a later one, none (nullopt) or pause(), with `bodies` up to date and get_stats() of that
    // iteration. It goes on from there as if it hadn't waited, to the last bit, while a pause
    // synchronizes the velocities.
    void set_target(std::optional<uint64_t> target);
    // Returns once it waits at its target: true, and `bodies` and the timestep are the caller's
    // until the next set_target(). False if it is paused, or finishes (or fails) before.
    bool wait_for_target();
    void set_timestep(double timestep);
    // The timestep set last, which the simulation uses from its next iteration
    double get_timestep() const;
    // Rethrows the exception that stopped the simulation thread, if any (after pause())
    void rethrow_error() const;
    // Whether its pulls go through a tree, which theta opens: the trees', but the GPU's while it
    // sums the pulls of few bodies with a mass directly (BarnesHutCuda::DIRECT_MASSIVE_MAX)
    virtual bool uses_tree() const;
    // `body_data`, the entries that the simulation started with, as they are now (paused): the
    // poles that precessed and the spin rates that tides changed, and every prime meridian turned
    // by its spin rate since the start, so that a run continuing from the bodies takes them
    std::vector<Config::IndexedBodyData> body_data_now(
            std::vector<Config::IndexedBodyData> body_data) const;

protected:
    // A copy, which the simulation thread reads while it runs: as a reference, it dangled when the
    // config passed in was a temporary (as two tests' were, which only AddressSanitizer saw)
    const Config::Simulation sim_cfg;
    Bodies& bodies;
    const double epsilon_squared;
    // The forces beyond the bodies' Newtonian pulls, if any act
    ExtraForceModel extra_forces;

    // Updates the velocities by the accelerations at the current positions times `kick` and, unless
    // `extra.kick` is 0, as it always is without extra forces, by the extra forces' accelerations
    // there times `extra.kick`, then the positions by the velocities times `drift`, which may be
    // negative (the fourth-order integrator's middle sub-step). The extra forces are evaluated
    // first if `extra.evaluate`: if not, their accelerations are those that a step evaluated last.
    // Runs on the simulation thread that run() starts and pause() joins: derived destructors must
    // pause a running simulation.
    virtual void step(double kick, double drift, const Cadence::Kick& extra) = 0;
    // Brings `bodies` up to date, on the simulation thread before it stops or waits at a target
    virtual void sync_bodies_to_host() {}
    // On the thread calling run() or pause(), before the simulation thread starts or after it
    // stopped
    virtual void on_run() {}
    virtual void on_pause() {}


private:
    std::atomic<double> requested_timestep;
    double timestep;  // of the current iteration
    uint64_t iteration = 0;
    std::atomic<bool> finished{false};
    BufferedMeanCalculator<float, 60> ips_calculator{};
    std::mutex state_mtx;
    std::mutex stats_mtx;
    State state{State::PAUSED};
    Stats stats{};
    StopWatch sw{StopWatch::State::PAUSED};
    RLCaller stats_update_rate_limiter{Constants::Simulation::STATS_UPDATE_TIMER};
    std::thread sim_thread;
    std::atomic<bool> stop{false};
    // The iteration that simulate() leaves its steps at: the last, or an earlier target, where it
    // waits. That it does, and what it waits for, change under the mutex.
    std::atomic<uint64_t> steps_end{sim_cfg.iterations};
    bool at_target = false;
    std::mutex target_mtx;
    std::condition_variable target_cv;
    std::exception_ptr error;
    // The velocities are this much time behind the positions, ahead if negative (the fourth-order
    // integrator's middle sub-step goes back in time)
    double velocity_lag = 0.0;
    Cadence cadence;  // of the extra forces
    // The time of the positions since the start, which the sources' frames turn with: the steps'
    // time (see simulate()), and within a step the sum of its sub-steps' drifts
    double positions_time = 0.0;

    bool wait_at_target();
    void simulate();
    void take_step(double kick, double drift, const Cadence::Kick& extra);
    void post_iteration();
    void update_stats();
};
