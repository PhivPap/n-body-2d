#include "Simulation/Simulation.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <random>
#include <span>
#include <stack>
#include <utility>

#include "Constants/Constants.hpp"
#include "Logger/Distance.hpp"
#include "Logger/Logger.hpp"


namespace {
using ExtraForces::Reaction;
using ExtraForces::Source;
using ExtraForces::Tesseral;
using ExtraForces::Vec;

Vec to_vec(const sf::Vector3<double>& v) {
    return {v.x, v.y, v.z};
}

// The fourth-order integrator's sub-steps, as fractions of the step: Yoshida's (1990) symmetric
// composition of three leapfrog steps, w1 = 1 / (2 - 2^(1/3)), w0 = 1 - 2 w1, w1 (the middle one
// goes back in time, by 1.7 steps)
constexpr double YOSHIDA_W1 = 1.0 / (2.0 - 1.25992104989487316477);
constexpr std::array<double, 3> FOURTH_ORDER{YOSHIDA_W1, 1.0 - 2.0 * YOSHIDA_W1, YOSHIDA_W1};
constexpr std::array<double, 1> LEAPFROG{1.0};

// The bodies of `body_data` that have a mass and an extra force that `realism` models: relativistic
// ones with relativity, unless it acts between all pairs, oblate ones up to their highest nonzero
// harmonic with oblateness, those with tesseral harmonics with tesseral, and tidal ones with tides.
// Throws std::runtime_error for tesseral harmonics or tides on the GPU (ExtraForces::pull()), which
// the configs' validation refuses.
std::vector<Source> extra_force_sources(const std::vector<Config::IndexedBodyData>& body_data,
        const Bodies& bodies, double epsilon_squared, const Config::Simulation& sim_cfg) {
    using Constants::Simulation::G;
    const Config::Simulation::Realism& realism = sim_cfg.realism;
    std::vector<Source> sources;
    for (const auto& [index, data] : body_data) {
        const bool relativistic =
                realism.relativity && !realism.all_pairs_relativity && data.relativistic;
        uint32_t degree = 0;
        for (size_t k = 0; realism.oblateness && k < data.zonal.size(); k++) {
            degree = data.zonal[k] != 0.0 ? static_cast<uint32_t>(k) + 2 : degree;
        }
        uint32_t tesseral_degree = 0;
        for (size_t k = 0; realism.tesseral && k < data.tesseral.size(); k++) {
            for (const auto [c, s] : data.tesseral[k]) {
                tesseral_degree = c != 0.0 || s != 0.0 ? static_cast<uint32_t>(k) + 2
                                                       : tesseral_degree;
            }
        }
        const double radius = data.radius_m.value_or(0.0);
        const double tide = realism.tides
                                    ? 3.0 * data.love_number.value_or(0.0) * G * std::pow(radius, 5)
                                    : 0.0;
        const double mass = bodies.mass(index);
        if (!(relativistic || degree > 0 || tesseral_degree > 0 || tide > 0.0) || mass == 0.0) {
            continue;
        }
        if ((tesseral_degree > 0 || tide > 0.0)
                && sim_cfg.simtype == Config::Simulation::SimType::BARNES_HUT_GPU) {
            throw std::runtime_error("Tesseral harmonics and tides need a CPU algorithm");
        }
        const double floor_sq = std::max(radius * radius, epsilon_squared);
        const Vec pole = to_vec(data.pole.value_or(sf::Vector3<double>()));
        const double spin_rate = data.spin_rate_rad_s.value_or(0.0);
        Source source{.index = index, .mass = mass, .inv_mass = 1.0 / mass, .mu = G * mass,
                .floor_sq = floor_sq, .inv_floor = 1.0 / std::sqrt(floor_sq),
                .relativistic = relativistic, .degree = degree, .radius = radius, .pole = pole,
                .zonal = {}, .tesseral_degree = tesseral_degree,
                .prime_meridian = to_vec(data.prime_meridian.value_or(sf::Vector3<double>())),
                .spin_rate = spin_rate, .axis_x = {}, .axis_y = {}, .tide = tide,
                .time_lag = data.time_lag_s.value_or(0.0), .spin = spin_rate * pole};
        std::copy_n(data.zonal.begin(), degree > 0 ? degree - 1 : 0, source.zonal + 2);
        sources.push_back(source);
    }
    if (!sources.empty()) {
        const auto count = [&sources](const auto& has) {
            return std::count_if(sources.begin(), sources.end(), has);
        };
        Log::info("Extra forces: {} relativistic, {} oblate, {} with tesseral harmonics and {} "
                  "tidal bodies", count([](const Source& source) { return source.relativistic; }),
                count([](const Source& source) { return source.degree > 0; }),
                count([](const Source& source) { return source.tesseral_degree > 0; }),
                count([](const Source& source) { return source.tide > 0.0; }));
    }
    return sources;
}

// The tesseral harmonics of the sources, by source: 0 beyond their tesseral degrees
std::vector<Tesseral> tesseral_harmonics(const std::vector<Source>& sources,
        const std::vector<Config::IndexedBodyData>& body_data) {
    std::vector<Tesseral> harmonics(sources.size(), Tesseral{});
    for (size_t s = 0; s < sources.size(); s++) {
        const auto it = std::ranges::find(body_data, sources[s].index,
                &Config::IndexedBodyData::index);
        for (uint32_t n = 2; n <= sources[s].tesseral_degree; n++) {
            for (uint32_t m = 1; m <= n; m++) {
                const auto [c, s_nm] = it->data.tesseral[n - 2][m - 1];
                harmonics[s].c[ExtraForces::tesseral_index(n, m)] = c;
                harmonics[s].s[ExtraForces::tesseral_index(n, m)] = s_nm;
            }
        }
    }
    return harmonics;
}

// The polar moments of inertia C of the sources whose spins take the torques of their extra forces,
// by source: those with a moment of inertia while precessing poles act, 0 for the others. Throws
// std::runtime_error on the GPU, whose pass doesn't sum torques.
std::vector<double> spin_moments(const std::vector<Source>& sources,
        const std::vector<Config::IndexedBodyData>& body_data,
        const Config::Simulation& sim_cfg) {
    const Config::Simulation::Realism& realism = sim_cfg.realism;
    std::vector<double> moments(sources.size(), 0.0);
    if (!realism.acts(*Config::Simulation::Realism::option("precessing_poles"))) {
        return moments;
    }
    for (size_t s = 0; s < sources.size(); s++) {
        const auto it = std::ranges::find(body_data, sources[s].index,
                &Config::IndexedBodyData::index);
        if (const std::optional<double> moment = it->data.moment_of_inertia) {
            moments[s] = *moment * sources[s].mass * sources[s].radius * sources[s].radius;
        }
    }
    if (std::ranges::any_of(moments, [](double moment) { return moment > 0.0; })) {
        if (sim_cfg.simtype == Config::Simulation::SimType::BARNES_HUT_GPU) {
            throw std::runtime_error("Precessing poles need a CPU algorithm");
        }
        Log::info("Extra forces: {} bodies' poles precess",
                std::ranges::count_if(moments, [](double moment) { return moment > 0.0; }));
    }
    return moments;
}

// Adds the 1PN pull of a relativistic source on the strictly lighter bodies first..last - 1 to
// their accelerations, and returns their pull on it. The source is a copy, which the stores to the
// accelerations can't alias: its fields stay in registers, and the loop vectorizes. EXTRA_LAG:
// whether the extra forces' kicks lag further than `lag`, by `extra_lag`, which takes a second
// evaluation of the term.
template <bool EXTRA_LAG>
Vec add_relativity(const Source source, const Bodies& bodies, uint64_t first, uint64_t last,
        double lag, double extra_lag, sf::Vector3<double>* acc) {
    const sf::Vector3<double>* const pos = bodies.pos_data();
    const sf::Vector3<double>* const vel = bodies.vel_data();
    const double* const mass = bodies.mass_data();
    const Vec at = to_vec(pos[source.index]), moving = to_vec(vel[source.index]);
    double sum_x = 0.0, sum_y = 0.0, sum_z = 0.0;  // of m a
    for (uint64_t i = first; i < last; i++) {
        const Vec a = ExtraForces::relativity(to_vec(pos[i]) - at, to_vec(vel[i]) - moving,
                mass[i], source, lag, EXTRA_LAG ? extra_lag : 0.0);
        const double lighter = mass[i] < source.mass ? 1.0 : 0.0;
        acc[i] += sf::Vector3<double>(a.x, a.y, a.z) * lighter;
        sum_x += mass[i] * lighter * a.x;
        sum_y += mass[i] * lighter * a.y;
        sum_z += mass[i] * lighter * a.z;
    }
    return -source.inv_mass * Vec{sum_x, sum_y, sum_z};
}

// Adds the acceleration field(i, r) of each body i of first..last - 1, at r from the source, to its
// acceleration, and returns their reaction on the source: the sum of -m a / M, and with TORQUE of
// -m r x a (else 0). The fields refer to their callers' copies of the source, which the stores to
// the accelerations can't alias: its fields stay in registers, and the loop vectorizes. Everything
// it calls is inlined, however large: the tesseral harmonics from the 6th degree (and with TORQUE
// from the 2nd) were left a call, and their loops didn't vectorize (2.3 times slower).
template <bool TORQUE, typename Field>
[[gnu::flatten]] Reaction pull_back(const Source& source, const Bodies& bodies, uint64_t first,
        uint64_t last, sf::Vector3<double>* acc, const Field& field) {
    const sf::Vector3<double>* const pos = bodies.pos_data();
    const double* const mass = bodies.mass_data();
    const Vec at = to_vec(pos[source.index]);
    double sum_x = 0.0, sum_y = 0.0, sum_z = 0.0;  // of m a
    double torque_x = 0.0, torque_y = 0.0, torque_z = 0.0;  // of m r x a
    for (uint64_t i = first; i < last; i++) {
        const Vec r = to_vec(pos[i]) - at;
        const Vec a = field(i, r);
        acc[i] += sf::Vector3<double>(a.x, a.y, a.z);
        sum_x += mass[i] * a.x;
        sum_y += mass[i] * a.y;
        sum_z += mass[i] * a.z;
        if constexpr (TORQUE) {
            const Vec torque = ExtraForces::cross(r, a);
            torque_x += mass[i] * torque.x;
            torque_y += mass[i] * torque.y;
            torque_z += mass[i] * torque.z;
        }
    }
    return {-source.inv_mass * Vec{sum_x, sum_y, sum_z}, Vec{-torque_x, -torque_y, -torque_z}};
}

// Adds the pull of an oblate source's harmonics up to J_DEGREE on the bodies first..last - 1 to
// their accelerations, and returns their reaction on it (see pull_back())
template <uint32_t DEGREE, bool TORQUE>
Reaction add_zonal(const Source source, const Bodies& bodies, uint64_t first, uint64_t last,
        sf::Vector3<double>* acc) {
    return pull_back<TORQUE>(source, bodies, first, last, acc,
            [&source](uint64_t, const Vec& r) { return ExtraForces::zonal<DEGREE>(r, source); });
}

// Adds the pull of a source's tesseral harmonics up to degree DEGREE, as add_zonal()
template <uint32_t DEGREE, bool TORQUE>
Reaction add_tesseral(const Source source, const Tesseral harmonics, const Bodies& bodies,
        uint64_t first, uint64_t last, sf::Vector3<double>* acc) {
    return pull_back<TORQUE>(source, bodies, first, last, acc,
            [&source, &harmonics](uint64_t, const Vec& r) {
                return ExtraForces::tesseral<DEGREE>(r, source, harmonics);
            });
}

// Adds the pull of the tides that the bodies first..last - 1 raise on a tidal source, as
// add_zonal(), from their velocities, which lag the positions by `lag`
template <bool TORQUE>
Reaction add_tides(const Source source, const Bodies& bodies, uint64_t first, uint64_t last,
        double lag, sf::Vector3<double>* acc) {
    const sf::Vector3<double>* const vel = bodies.vel_data();
    const double* const mass = bodies.mass_data();
    const Vec moving = to_vec(vel[source.index]);
    return pull_back<TORQUE>(source, bodies, first, last, acc,
            [&source, vel, mass, moving, lag](uint64_t i, const Vec& r) {
                return ExtraForces::tide(r, to_vec(vel[i]) - moving, mass[i], source, lag);
            });
}

// Whether relativity acts between all pairs: with the option on, and a body with a mass to pull the
// others. Throws std::runtime_error if the algorithm isn't All Pairs, which the configs' validation
// refuses: the trees evaluate the extra forces by slices of the bodies.
bool acts_between_all_pairs(const Config::Simulation& sim_cfg, const Bodies& bodies) {
    const Config::Simulation::Realism& realism = sim_cfg.realism;
    if (!(realism.relativity && realism.all_pairs_relativity)
            || std::none_of(bodies.mass_data(), bodies.mass_data() + bodies.n,
                    [](double mass) { return mass > 0.0; })) {
        return false;
    }
    if (sim_cfg.simtype != Config::Simulation::SimType::ALL_PAIRS) {
        throw std::runtime_error("Relativity between all pairs needs the All Pairs algorithm");
    }
    Log::info("Extra forces: relativity between all pairs (the EIH equations)");
    return true;
}

// Adds the 1PN accelerations of the EIH equations to acc, from the positions in `bodies` and the
// velocities, which lag them by `lag` and are brought to their time by the Newtonian accelerations:
// every body's pulls, not only one pair's as in ExtraForces::relativity(). When the extra forces
// kick every few steps, their share of the velocities lags by `extra_lag` more, which a first
// evaluation brings forward as there.
void add_all_pairs_relativity(Eih::Arrays& b, const Bodies& bodies, double floor_sq, double lag,
        double extra_lag, sf::Vector3<double>* acc) {
    for (uint64_t i = 0; i < bodies.n; i++) {
        b.x[i] = bodies.pos(i).x;
        b.y[i] = bodies.pos(i).y;
        b.z[i] = bodies.pos(i).z;
        b.mu[i] = Constants::Simulation::G * bodies.mass(i);
    }
    Eih::newtonian(b, floor_sq);
    // Brought forward by the Newtonian accelerations, and by `extra` times the 1PN ones
    const auto set_velocities = [&b, &bodies, lag](double extra) {
        for (uint64_t i = 0; i < bodies.n; i++) {
            b.vx[i] = bodies.vel(i).x + lag * b.ax[i] + extra * b.out_x[i];
            b.vy[i] = bodies.vel(i).y + lag * b.ay[i] + extra * b.out_y[i];
            b.vz[i] = bodies.vel(i).z + lag * b.az[i] + extra * b.out_z[i];
            b.v_sq[i] = b.vx[i] * b.vx[i] + b.vy[i] * b.vy[i] + b.vz[i] * b.vz[i];
        }
    };
    set_velocities(0.0);
    Eih::post_newtonian(b, floor_sq);
    if (extra_lag != 0.0) {
        set_velocities(extra_lag);
        Eih::post_newtonian(b, floor_sq);
    }
    for (uint64_t i = 0; i < bodies.n; i++) {
        acc[i] += {b.out_x[i], b.out_y[i], b.out_z[i]};
    }
}

// add_zonal() for the source's degree: a loop of its own for each, with the recursion unrolled,
// which vectorizes
template <bool TORQUE, uint32_t DEGREE = Constants::Simulation::ZONAL_DEGREE_MAX>
Reaction add_zonal_to_degree(const Source& source, const Bodies& bodies, uint64_t first,
        uint64_t last, sf::Vector3<double>* acc) {
    if constexpr (DEGREE > 2) {
        if (source.degree < DEGREE) {
            return add_zonal_to_degree<TORQUE, DEGREE - 1>(source, bodies, first, last, acc);
        }
    }
    return add_zonal<DEGREE, TORQUE>(source, bodies, first, last, acc);
}

// add_tesseral() for the source's tesseral degree, as add_zonal_to_degree()
template <bool TORQUE, uint32_t DEGREE = Constants::Simulation::TESSERAL_DEGREE_MAX>
Reaction add_tesseral_to_degree(const Source& source, const Tesseral& harmonics,
        const Bodies& bodies, uint64_t first, uint64_t last, sf::Vector3<double>* acc) {
    if constexpr (DEGREE > 2) {
        if (source.tesseral_degree < DEGREE) {
            return add_tesseral_to_degree<TORQUE, DEGREE - 1>(source, harmonics, bodies, first,
                    last, acc);
        }
    }
    return add_tesseral<DEGREE, TORQUE>(source, harmonics, bodies, first, last, acc);
}

// Adds the pulls of a source's harmonics and tides on the bodies first..last - 1 to their
// accelerations, and returns their reactions on it: with TORQUE, its spin takes their torques
template <bool TORQUE>
Reaction add_figure(const Source& source, const Tesseral& harmonics, const Bodies& bodies,
        uint64_t first, uint64_t last, double lag, sf::Vector3<double>* acc) {
    Reaction reaction{};
    const auto add = [&reaction](const Reaction& term) {
        reaction = {reaction.acc + term.acc, reaction.torque + term.torque};
    };
    if (source.degree > 0) {
        add(add_zonal_to_degree<TORQUE>(source, bodies, first, last, acc));
    }
    if (source.tesseral_degree > 0) {
        add(add_tesseral_to_degree<TORQUE>(source, harmonics, bodies, first, last, acc));
    }
    if (source.tide > 0.0) {
        add(add_tides<TORQUE>(source, bodies, first, last, lag, acc));
    }
    return reaction;
}
}  // namespace


Simulation::Simulation(const Config::Simulation& sim_cfg, Bodies& bodies,
        const std::vector<Config::IndexedBodyData>& body_data)
        : sim_cfg(sim_cfg), bodies(bodies),
          epsilon_squared(std::max(
                  std::pow(compute_plummer_softening(bodies, sim_cfg), 2),
                  Constants::Simulation::MIN_EPSILON_SQUARED)),
          extra_sources(extra_force_sources(body_data, bodies, epsilon_squared, sim_cfg)),
          all_pairs_relativity(acts_between_all_pairs(sim_cfg, bodies)),
          extra_forces(!extra_sources.empty() || all_pairs_relativity),
          requested_timestep(sim_cfg.timestep), timestep(sim_cfg.timestep),
          tesseral(tesseral_harmonics(extra_sources, body_data)),
          moments(spin_moments(extra_sources, body_data, sim_cfg)),
          extra_torques(extra_sources.size()), opening_torques(extra_sources.size()),
          all_pairs(all_pairs_relativity ? bodies.n : 0) {
    for (size_t s = 0; s < extra_sources.size(); s++) {
        spins.push_back((moments[s] * extra_sources[s].spin_rate) * extra_sources[s].pole);
    }
}

Simulation::~Simulation() {
    assert(!sim_thread.joinable());  // derived destructors pause a running simulation
}

Simulation::State Simulation::get_state() {
    std::lock_guard state_lock(state_mtx);
    return state;
}

Simulation::Stats Simulation::get_stats() {
    std::lock_guard stats_lock(stats_mtx);
    return stats;
}

bool Simulation::is_finished() const {
    return finished;
}

void Simulation::run() {
    std::lock_guard state_lock(state_mtx);
    if (state != State::PAUSED) {
        Log::warning("Cannot run simulation, it is not paused");
        return;
    }
    stop = false;
    on_run();
    sw.resume();  // before the thread, which reads it for the stats
    try {
        sim_thread = std::thread(&Simulation::simulate, this);
    }
    catch (...) {
        sw.pause();
        on_pause();
        throw;
    }
    state = State::RUNNING;
}

void Simulation::pause() {
    std::lock_guard state_lock(state_mtx);
    if (state != State::RUNNING) {
        Log::warning("Cannot pause simulation, it is not running");
        return;
    }
    state = State::PAUSED;
    stop = true;
    sim_thread.join();
    on_pause();
    sw.pause();
}

void Simulation::set_timestep(double timestep) {
    requested_timestep.store(timestep, std::memory_order::relaxed);
}

double Simulation::get_timestep() const {
    return requested_timestep.load(std::memory_order::relaxed);
}

void Simulation::rethrow_error() const {
    if (error) {
        std::rethrow_exception(error);
    }
}

bool Simulation::uses_tree() const {
    return sim_cfg.simtype != Config::Simulation::SimType::ALL_PAIRS;
}

void Simulation::simulate() {
    timestep = requested_timestep.load(std::memory_order::relaxed);
    const std::span<const double> sub_steps =
            sim_cfg.realism.fourth_order ? std::span<const double>(FOURTH_ORDER) : LEAPFROG;
    // The positions' time after a step counts the steps since the run started or the timestep
    // changed: summed drift by drift, it took a rounding error every (sub-)step, which added up
    // (in 50 years, 1.4 s of 9.51 s leapfrog steps and 5.3 s of 12 s fourth-order ones, which
    // turned Mars' frame by 0.02 degrees)
    double counted_from = positions_time, counted_timestep = timestep;
    uint64_t counted_steps = 0;
    try {
        // Leapfrog (kick, drift, kick), with each step's last half kick done with the next step's
        // first: the velocities lag the positions by half a step in between. The fourth-order
        // integrator's steps are leapfrog steps of their sub-steps' durations, fused alike.
        while (!stop && iteration < sim_cfg.iterations) {
            if (timestep != counted_timestep) {
                counted_from = positions_time;
                counted_timestep = timestep;
                counted_steps = 0;
            }
            for (size_t k = 0; k < sub_steps.size(); k++) {
                const double drift = sub_steps[k] * timestep;
                const double kick = velocity_lag + 0.5 * drift;
                const double extra = extra_kick(kick, k == 0);
                const bool evaluates = extra != 0.0 && !extra_known;
                if (evaluates) {
                    prepare_extra_sources();
                }
                step(kick, drift, extra);
                if (evaluates) {
                    opening_torques = extra_torques;
                }
                spin_kick += extra;
                extra_known = false;
                velocity_lag = 0.5 * drift;
                positions_time += drift;
            }
            positions_time = counted_from + static_cast<double>(++counted_steps) * timestep;
            post_iteration();
        }
        if (velocity_lag > 0.0) {
            const double extra = closing_extra_kick();
            if (extra != 0.0) {
                prepare_extra_sources();
            }
            step(velocity_lag, 0.0, extra);
            // Its accelerations open the next block if one starts there (every step at K = 1)
            if (extra != 0.0 && (sim_cfg.realism.extra_force_interval == 1 || extra_steps == 0)) {
                opening_torques = extra_torques;
            }
            spin_kick += extra;
            extra_known = extra != 0.0;
            velocity_lag = 0.0;
        }
        // `bodies` must hold the final state before the simulation is reported finished
        sync_bodies_to_host();
    }
    catch (...) {
        // The main thread finds the simulation finished, pauses it and rethrows the error
        error = std::current_exception();
    }
    if (error || iteration >= sim_cfg.iterations) {
        finished = true;
        Log::info("Simulation {}", error ? "stopped by an error" : "finished");
    }
}

// Before an evaluation of the extra forces: the spins take the extra kicks since the last one with
// its torques, as the velocities took them with its accelerations, the sources' poles and their
// tides' spins follow them, and the sources' frames turn to the positions' time. Having taken the
// velocities' extra kicks, the spins lag the positions as their extra share does: the poles and the
// tides' spins come from them brought forward by the torques that opened the last block (as the
// 1PN term brings the velocities forward by their pulls), which leaves an error of the second
// order in the step. Half a step behind, a pole that precesses made the integrators first order.
void Simulation::prepare_extra_sources() {
    for (size_t s = 0; s < extra_sources.size(); s++) {
        Source& source = extra_sources[s];
        if (moments[s] > 0.0) {
            spins[s] = spins[s] + spin_kick * extra_torques[s];
            const Vec spin = spins[s] + (velocity_lag + extra_lag) * opening_torques[s];
            source.pole = ExtraForces::inv_sqrt(dot(spin, spin)) * spin;
            source.spin = (1.0 / moments[s]) * spin;
        }
        if (source.tesseral_degree > 0) {
            ExtraForces::orient(source, positions_time);
        }
    }
    spin_kick = 0.0;
}

// The extra forces' kick in the next (sub-)step, whose Newtonian kick is `kick`, starting a step if
// `step_start`: an impulse splitting. They are evaluated at the start of every block of
// K = extra_force_interval steps, kick by half the block's steps' worth then and by the rest at its
// end, fused with the next block's first half; at K = 1 that is with every Newtonian kick, the
// fourth-order integrator's sub-steps' too. The block's kicks add up to its duration, whatever the
// timesteps. A synchronization kicked by the part of the block that had elapsed, which the next
// step takes back with the same accelerations (extra_forces_known()): the block goes on, and a
// paused run only differs from an uninterrupted one by rounding.
double Simulation::extra_kick(double kick, bool step_start) {
    const uint32_t interval = sim_cfg.realism.extra_force_interval;
    if (!extra_forces) {
        return 0.0;
    }
    if (interval == 1) {
        return kick;
    }
    if (!step_start) {
        return 0.0;
    }
    extra_lag = extra_elapsed - extra_opened - extra_synchronized - velocity_lag;
    double extra = -std::exchange(extra_synchronized, 0.0);
    if (extra_steps == 0) {
        const double opening = 0.5 * interval * timestep;
        extra += extra_elapsed - extra_opened + opening;
        extra_opened = opening;
        extra_elapsed = 0.0;
    }
    extra_steps = (extra_steps + 1) % interval;
    extra_elapsed += timestep;
    return extra;
}

// The extra forces' share of the closing half kick, which synchronizes the velocities with the
// positions: the part of the block that elapsed, less the kick ahead of it (negative before the
// block's middle)
double Simulation::closing_extra_kick() {
    if (!extra_forces) {
        return 0.0;
    }
    if (sim_cfg.realism.extra_force_interval == 1) {
        return velocity_lag;
    }
    extra_lag = extra_elapsed - extra_opened - velocity_lag;
    extra_synchronized = extra_elapsed - extra_opened;
    return extra_synchronized;
}

// The stats then count the iteration that ended, which the positions' time includes
void Simulation::post_iteration() {
    iteration++;
    stats_update_rate_limiter.try_call(std::bind(&Simulation::update_stats, this));
    timestep = requested_timestep.load(std::memory_order::relaxed);
}

double Simulation::compute_plummer_softening(const Bodies& bodies,
        const Config::Simulation& sim_cfg, double max_samples) {
    if (sim_cfg.softening_length_m) {
        Log::info("Plummer softening (epsilon): {}",
                Log::Distance::from(*sim_cfg.softening_length_m));
        return *sim_cfg.softening_length_m;
    }
    const double factor = *sim_cfg.softening_factor;
    if (factor == 0.0) {
        Log::info("Plummer softening disabled (softening_factor=0)");
        return 0.0;
    }
    if (bodies.n <= 1) {
        return 0.0;
    }

    const auto compute_avg_pairwise_distance = [&bodies]() -> double {
        double dist_sum = 0.0;
        for (uint64_t i = 0; i < bodies.n; i++) {
            for (uint64_t j = i + 1; j < bodies.n; j++) {
                dist_sum += distance(bodies.pos(i), bodies.pos(j));
            }
        }
        const auto avg_pairwise_distance = dist_sum / (bodies.n * (bodies.n - 1) / 2);
        Log::info("Average inter-body distance: {}", Log::Distance::from(avg_pairwise_distance));
        return avg_pairwise_distance;
    };

    const auto estimate_avg_pairwise_distance = [&bodies, samples = max_samples]() -> double {
        std::mt19937_64 rng(0);  // the same softening every run
        std::uniform_int_distribution<size_t> uniform(0, bodies.n - 1);
        double dist_sum = 0.0;
        for (uint64_t s = 0; s < samples; s++) {
            const uint64_t i = uniform(rng);
            uint64_t j = uniform(rng);
            while (i == j)
                j = uniform(rng);
            dist_sum += distance(bodies.pos(i), bodies.pos(j));
        }
        const auto avg_pairwise_distance = dist_sum / samples;
        Log::info("Average inter-body distance: {} (estimated with samples={})",
                Log::Distance::from(avg_pairwise_distance), samples);
        return avg_pairwise_distance;
    };

    const auto avg_distance = bodies.n * bodies.n <= max_samples ? compute_avg_pairwise_distance()
                                                                 : estimate_avg_pairwise_distance();
    const auto epsilon = avg_distance * factor;
    Log::info("Plummer softening (epsilon): {:.5g} (softening_factor={})", epsilon, factor);
    return epsilon;
}

double Simulation::distance(const sf::Vector3<double>& pos_a, const sf::Vector3<double>& pos_b) {
    const sf::Vector3<double> diff = pos_a - pos_b;
    return std::sqrt(diff.x * diff.x + diff.y * diff.y + diff.z * diff.z);
}

double Simulation::get_velocity_lag() const {
    return velocity_lag;
}

double Simulation::get_extra_lag() const {
    return extra_lag;
}

bool Simulation::extra_forces_known() const {
    return extra_known;
}

// The terms between all pairs, then those of each source in turn, each in a loop over the bodies
// (ExtraForces::pull() sums a source's body by body)
void Simulation::extra_accelerations(uint64_t first, uint64_t last, sf::Vector3<double>* acc,
        Reaction* reactions) const {
    std::fill(acc + first, acc + last, sf::Vector3<double>());
    if (all_pairs_relativity) {
        assert(first == 0 && last == bodies.n);
        add_all_pairs_relativity(all_pairs, bodies, epsilon_squared, velocity_lag, extra_lag, acc);
    }
    for (size_t s = 0; s < extra_sources.size(); s++) {
        const Source& source = extra_sources[s];
        Reaction reaction{};
        if (source.relativistic) {
            reaction.acc = extra_lag == 0.0 ? add_relativity<false>(source, bodies, first, last,
                                                      velocity_lag, extra_lag, acc)
                                            : add_relativity<true>(source, bodies, first, last,
                                                      velocity_lag, extra_lag, acc);
        }
        // Only the harmonics and tides turn a spin: the 1PN field is a point's
        const Reaction figure = moments[s] > 0.0
                                        ? add_figure<true>(source, tesseral[s], bodies, first,
                                                  last, velocity_lag, acc)
                                        : add_figure<false>(source, tesseral[s], bodies, first,
                                                  last, velocity_lag, acc);
        reactions[s] = {reaction.acc + figure.acc, figure.torque};
    }
}

void Simulation::add_extra_reactions(sf::Vector3<double>* acc, const Reaction* reactions,
        uint32_t slices) {
    std::fill(extra_torques.begin(), extra_torques.end(), Vec{});
    for (uint32_t slice = 0; slice < slices; slice++) {
        for (size_t s = 0; s < extra_sources.size(); s++) {
            const Reaction& reaction = reactions[slice * extra_sources.size() + s];
            acc[extra_sources[s].index] += {reaction.acc.x, reaction.acc.y, reaction.acc.z};
            extra_torques[s] = extra_torques[s] + reaction.torque;
        }
    }
}

// The frames turned at their configured spin rates during the run, about the poles as they moved
std::vector<Config::IndexedBodyData> Simulation::body_data_now(
        std::vector<Config::IndexedBodyData> body_data) const {
    for (auto& [index, data] : body_data) {
        const auto it = std::ranges::find(extra_sources, index, &Source::index);
        const size_t s = it - extra_sources.begin();
        const bool precessing = it != extra_sources.end() && moments[s] > 0.0;
        const Vec spin = precessing ? spins[s] + spin_kick * extra_torques[s] : Vec{};
        const double spin_length = std::sqrt(dot(spin, spin));
        if (precessing) {
            data.pole = sf::Vector3<double>(spin.x, spin.y, spin.z) / spin_length;
        }
        if (data.prime_meridian && data.pole) {
            Source frame{};
            frame.pole = to_vec(*data.pole);
            frame.prime_meridian = to_vec(*data.prime_meridian);
            frame.spin_rate = data.spin_rate_rad_s.value_or(0.0);
            ExtraForces::orient(frame, positions_time);
            data.prime_meridian = {frame.axis_x.x, frame.axis_x.y, frame.axis_x.z};
        }
        if (precessing) {
            data.spin_rate_rad_s = spin_length / moments[s];
        }
    }
    return body_data;
}

void Simulation::update_stats() {
    const auto elapsed_s = sw.elapsed<std::chrono::seconds, 6>();
    std::lock_guard stats_lock(stats_mtx);
    const auto iter_delta = iteration - stats.iteration;
    const auto dt = elapsed_s - stats.real_elapsed_s;
    ips_calculator.register_value(iter_delta / dt);

    stats.iteration = iteration;
    stats.ips = ips_calculator.get_mean<float>();
    stats.real_elapsed_s = elapsed_s;
    // The steps since the last update times the timestep counted those before a change of it at
    // the new one: the date was hours off after a change at a million steps a second
    stats.simulated_elapsed_s = positions_time;
}
