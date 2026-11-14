#pragma once

#include <exception>
#include <mutex>
#include <thread>
#include <vector>

#include "Body/Body.hpp"
#include "BufferedMeanCalculator/BufferedMeanCalculator.hpp"
#include "Config/Config.hpp"
#include "Constants/Constants.hpp"
#include "RLCaller/RLCaller.hpp"
#include "Simulation/Eih.hpp"
#include "Simulation/ExtraForces.hpp"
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
    // The bodies whose extra forces the realism options model, if they have a mass: relativistic
    // ones with relativity (unless between all pairs), oblate ones with oblateness, those with
    // tesseral harmonics with tesseral, those with a Love number with tides. The others' extra
    // forces are 0. Their frames turn and their poles precess before every evaluation.
    std::vector<ExtraForces::Source> extra_sources;
    // Whether relativity acts between all pairs (the EIH equations, All Pairs only), on bodies of
    // which at least one has a mass
    const bool all_pairs_relativity;
    // Whether any extra force acts: without, the simulation is the plain one
    const bool extra_forces;

    static double compute_plummer_softening(const Bodies& bodies, const Config::Simulation& sim_cfg,
            double max_samples = Constants::Simulation::MAX_PAIRWISE_SOFTENING_COMPUTATIONS);
    static double distance(const sf::Vector3<double>& pos_a, const sf::Vector3<double>& pos_b);
    // How far behind the positions in time the velocities that step() starts from are: half the
    // last (sub-)step while the simulation runs, 0 after a synchronization
    double get_velocity_lag() const;
    // How much further behind the positions the extra forces' share of those velocities is, when
    // step() evaluates them: 0 if they kick every step
    double get_extra_lag() const;
    // Whether step() kicks by the extra forces' accelerations that it evaluated last rather than
    // evaluating them: after a synchronization that evaluated them, at the same positions. They
    // are those that the step would have had without the synchronization, while evaluating them
    // again would take the synchronized velocities, so that the run would depend on its pauses.
    bool extra_forces_known() const;
    // Sets acc[first..last - 1] to the extra forces' accelerations of those bodies, from their
    // positions and velocities in `bodies` before the step changes them, and reactions[s] to the
    // acceleration that they give extra_sources[s] in return. The velocities may lag the positions
    // (velocity_lag, extra_lag): the relativistic terms bring them to the positions' time. Slices
    // of the bodies may be evaluated at once on several threads, but between all pairs, which
    // takes them all, on one.
    void extra_accelerations(uint64_t first, uint64_t last, sf::Vector3<double>* acc,
            ExtraForces::Reaction* reactions) const;
    // Adds to the sources' accelerations the reactions of `slices` slices of the bodies, one
    // after the other in `reactions`, each as extra_accelerations() gave them, and keeps their
    // torques for the spins
    void add_extra_reactions(sf::Vector3<double>* acc, const ExtraForces::Reaction* reactions,
            uint32_t slices);

    // Updates the velocities by the accelerations at the current positions times `kick` and, unless
    // `extra_kick` is 0, by the extra forces' accelerations there times `extra_kick`, then the
    // positions by the velocities times `drift`, which may be negative (the fourth-order
    // integrator's middle sub-step). The extra forces are evaluated only when `extra_kick` isn't
    // 0, which it always is without extra forces, unless extra_forces_known().
    // Runs on the simulation thread that run() starts and pause() joins: derived destructors must
    // pause a running simulation.
    virtual void step(double kick, double drift, double extra_kick) = 0;
    // Brings `bodies` up to date, on the simulation thread before it stops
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
    std::exception_ptr error;
    // The velocities are this much time behind the positions, ahead if negative (the fourth-order
    // integrator's middle sub-step goes back in time)
    double velocity_lag = 0.0;
    double extra_lag = 0.0;     // see get_extra_lag()
    // The extra forces every `extra_force_interval` steps: the block of steps since they were
    // evaluated, its duration, the kick ahead of it given then, and the kick that the last
    // synchronization added, which the next step takes back (see extra_kick())
    uint32_t extra_steps = 0;
    double extra_elapsed = 0.0;
    double extra_opened = 0.0;
    double extra_synchronized = 0.0;
    bool extra_known = false;  // see extra_forces_known()
    // The tesseral harmonics of the extra forces' sources, by source
    const std::vector<ExtraForces::Tesseral> tesseral;
    // The time of the positions since the start, which the sources' frames turn with: the steps'
    // time (see simulate()), and within a step the sum of its sub-steps' drifts
    double positions_time = 0.0;
    // The spins (angular momenta) of the sources whose poles precess, by source (0 for the
    // others), their polar moments of inertia (0 for the others), the torques of the last
    // evaluation of the extra forces, and the extra kicks since then, which the spins take with
    // those torques before the next evaluation (see prepare_extra_sources())
    std::vector<ExtraForces::Vec> spins;
    std::vector<double> moments;
    std::vector<ExtraForces::Vec> extra_torques;
    double spin_kick = 0.0;
    // The torques of the last evaluation that opened a block of steps, which bring the spins
    // forward to the positions' time (see prepare_extra_sources()): a synchronization's in the
    // middle of a block, whose kick the next step takes back, leaves them as they were
    std::vector<ExtraForces::Vec> opening_torques;
    // The pass between all pairs' copy of the bodies
    mutable Eih::Arrays all_pairs;

    void simulate();
    void prepare_extra_sources();
    double extra_kick(double kick, bool step_start);
    double closing_extra_kick();
    void post_iteration();
    void update_stats();
};
