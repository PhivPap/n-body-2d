#pragma once

#include <cstdint>
#include <vector>

#include "Body/Body.hpp"
#include "Config/Config.hpp"
#include "Simulation/Eih.hpp"
#include "Simulation/ExtraForces.hpp"


// The extra forces of a run: what its realism options add to the pulls of point masses, by the data
// of the Bodies section and the formulas of ExtraForces.hpp and Eih.hpp. It keeps the bodies that
// they come from, whose spins and frames turn as the run goes on, and evaluates them on the CPU: the
// GPU's kernels take the sources and the lags from here.
//
// The simulation calls prepare() before every step that evaluates them, and kick_spins() after every
// step. The step itself calls accelerations() for all the bodies, then add_reactions().
//
// A new force of single bodies takes an option (Config::Simulation::Realism), its data
// (Config::BodyData), what it needs of them in ExtraForces::Source (extra_force_sources()), its
// formula in ExtraForces.hpp, and a loop over the other bodies like add_tides(), which add_figure()
// calls: the algorithms stay as they are. The GPU takes it as a term of ExtraForces::pull(). One of
// another shape is a pass of its own in accelerations(), as relativity between all pairs is.
class ExtraForceModel {
public:
    // `body_data`: the entries of the Bodies section, by body index, of which the realism options
    // take what they model. `epsilon_squared`: the softening's square, the floor of the squared
    // distances. Throws std::runtime_error for the options that the algorithm can't take, which the
    // configs' validation refuses.
    ExtraForceModel(const Config::Simulation& sim_cfg, const Bodies& bodies,
            const std::vector<Config::IndexedBodyData>& body_data, double epsilon_squared);

    // Whether any extra force acts: without, the simulation is the plain one
    bool act() const;
    // The bodies whose extra forces the realism options model, if they have a mass: relativistic
    // ones with relativity (unless between all pairs), oblate ones with oblateness, those with
    // tesseral harmonics with tesseral, those with a Love number with tides. The others' extra
    // forces are 0. Their frames turn and their poles precess before every evaluation.
    const std::vector<ExtraForces::Source>& get_sources() const;
    // How far behind the positions in time the velocities are that an evaluation takes: half the
    // last (sub-)step while the simulation runs, 0 after a synchronization
    double get_velocity_lag() const;
    // How much further behind the extra forces' share of those velocities is (Cadence::Kick::lag)
    double get_extra_lag() const;

    // Sets acc[first..last - 1] to the extra forces' accelerations of those bodies, from their
    // positions and velocities before the step changes them, and reactions[s] to the acceleration
    // that they give source s in return. The relativistic terms bring the velocities to the
    // positions' time. Slices of the bodies may be evaluated at once on several threads, but
    // between all pairs, which takes them all, on one.
    void accelerations(uint64_t first, uint64_t last, sf::Vector3<double>* acc,
            ExtraForces::Reaction* reactions) const;
    // Adds to the sources' accelerations the reactions of `slices` slices of the bodies, one after
    // the other in `reactions`, each as accelerations() gave them, and keeps their torques for the
    // spins
    void add_reactions(sf::Vector3<double>* acc, const ExtraForces::Reaction* reactions,
            uint32_t slices);

    // Brings the sources to the time of an evaluation's positions, `time` after the start: their
    // poles, spins and frames. The velocities lag as get_velocity_lag() and get_extra_lag() then
    // say.
    void prepare(double time, double velocity_lag, double extra_lag);
    // Kicks the spins by the last evaluation's torques times `kick`, as the step did the velocities
    // by its accelerations. `opens_block`: whether that step made the evaluation, and opened a block
    // of steps with it (Cadence::Kick::opens_block).
    void kick_spins(double kick, bool opens_block);
    // `body_data`, as the constructor took it, as it is `time` after the start: the poles that
    // precessed and the spin rates that tides changed, and every prime meridian turned by its spin
    // rate since the start
    std::vector<Config::IndexedBodyData> body_data_now(
            std::vector<Config::IndexedBodyData> body_data, double time) const;

private:
    const Bodies& bodies;
    const double epsilon_squared;
    std::vector<ExtraForces::Source> sources;
    // Whether relativity acts between all pairs (the EIH equations, All Pairs only), on bodies of
    // which at least one has a mass
    const bool all_pairs_relativity;
    const std::vector<ExtraForces::Tesseral> tesseral;  // the sources' tesseral harmonics
    // The polar moments of inertia of the sources whose poles precess, by source (0 for the
    // others), their spins (angular momenta; 0 for the others), the torques of the last evaluation,
    // and the extra kicks since then, which the spins take with those torques before the next
    // evaluation (see prepare())
    const std::vector<double> moments;
    std::vector<ExtraForces::Vec> spins;
    std::vector<ExtraForces::Vec> torques;
    double spin_kick = 0.0;
    // The torques of the last evaluation that opened a block of steps, which bring the spins
    // forward to the positions' time (see prepare()): a synchronization's in the middle of a block,
    // whose kick the next step takes back, leaves them as they were
    std::vector<ExtraForces::Vec> opening_torques;
    double velocity_lag = 0.0;
    double extra_lag = 0.0;
    // The pass between all pairs' copy of the bodies
    mutable Eih::Arrays all_pairs;
};
