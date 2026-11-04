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
using ExtraForces::Source;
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
// harmonic with oblateness
std::vector<Source> extra_force_sources(const std::vector<Config::IndexedBodyData>& body_data,
        const Bodies& bodies, double epsilon_squared, const Config::Simulation::Realism& realism) {
    std::vector<Source> sources;
    for (const auto& [index, data] : body_data) {
        const bool relativistic =
                realism.relativity && !realism.all_pairs_relativity && data.relativistic;
        uint32_t degree = 0;
        for (size_t k = 0; realism.oblateness && k < data.zonal.size(); k++) {
            degree = data.zonal[k] != 0.0 ? static_cast<uint32_t>(k) + 2 : degree;
        }
        const double mass = bodies.mass(index);
        if (!(relativistic || degree > 0) || mass == 0.0) {
            continue;
        }
        const double radius = data.radius_m.value_or(0.0);
        const double floor_sq = std::max(radius * radius, epsilon_squared);
        Source source{.index = index, .mass = mass, .inv_mass = 1.0 / mass,
                .mu = Constants::Simulation::G * mass, .floor_sq = floor_sq,
                .inv_floor = 1.0 / std::sqrt(floor_sq), .relativistic = relativistic,
                .degree = degree, .radius = radius,
                .pole = to_vec(data.pole.value_or(sf::Vector3<double>())), .zonal = {}};
        std::copy_n(data.zonal.begin(), degree > 0 ? degree - 1 : 0, source.zonal + 2);
        sources.push_back(source);
    }
    if (!sources.empty()) {
        Log::info("Extra forces: {} relativistic and {} oblate bodies",
                std::count_if(sources.begin(), sources.end(),
                        [](const Source& source) { return source.relativistic; }),
                std::count_if(sources.begin(), sources.end(),
                        [](const Source& source) { return source.degree > 0; }));
    }
    return sources;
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

// Adds the pull of an oblate source's harmonics up to J_DEGREE on the bodies first..last - 1 to
// their accelerations, and returns their pull on it. The source is a copy, as in add_relativity().
template <uint32_t DEGREE>
Vec add_zonal(const Source source, const Bodies& bodies, uint64_t first, uint64_t last,
        sf::Vector3<double>* acc) {
    const sf::Vector3<double>* const pos = bodies.pos_data();
    const double* const mass = bodies.mass_data();
    const Vec at = to_vec(pos[source.index]);
    double sum_x = 0.0, sum_y = 0.0, sum_z = 0.0;  // of m a
    for (uint64_t i = first; i < last; i++) {
        const Vec a = ExtraForces::zonal<DEGREE>(to_vec(pos[i]) - at, source);
        acc[i] += sf::Vector3<double>(a.x, a.y, a.z);
        sum_x += mass[i] * a.x;
        sum_y += mass[i] * a.y;
        sum_z += mass[i] * a.z;
    }
    return -source.inv_mass * Vec{sum_x, sum_y, sum_z};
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
template <uint32_t DEGREE = Constants::Simulation::ZONAL_DEGREE_MAX>
Vec add_zonal_to_degree(const Source& source, const Bodies& bodies, uint64_t first, uint64_t last,
        sf::Vector3<double>* acc) {
    if constexpr (DEGREE > 2) {
        if (source.degree < DEGREE) {
            return add_zonal_to_degree<DEGREE - 1>(source, bodies, first, last, acc);
        }
    }
    return add_zonal<DEGREE>(source, bodies, first, last, acc);
}
}  // namespace


Simulation::Simulation(const Config::Simulation& sim_cfg, Bodies& bodies,
        const std::vector<Config::IndexedBodyData>& body_data)
        : sim_cfg(sim_cfg), bodies(bodies),
          epsilon_squared(std::max(
                  std::pow(compute_plummer_softening(bodies, sim_cfg), 2),
                  Constants::Simulation::MIN_EPSILON_SQUARED)),
          extra_sources(extra_force_sources(body_data, bodies, epsilon_squared, sim_cfg.realism)),
          all_pairs_relativity(acts_between_all_pairs(sim_cfg, bodies)),
          extra_forces(!extra_sources.empty() || all_pairs_relativity),
          requested_timestep(sim_cfg.timestep), timestep(sim_cfg.timestep),
          all_pairs(all_pairs_relativity ? bodies.n : 0) {}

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

void Simulation::simulate() {
    timestep = requested_timestep.load(std::memory_order::relaxed);
    const std::span<const double> sub_steps =
            sim_cfg.realism.fourth_order ? std::span<const double>(FOURTH_ORDER) : LEAPFROG;
    try {
        // Leapfrog (kick, drift, kick), with each step's last half kick done with the next step's
        // first: the velocities lag the positions by half a step in between. The fourth-order
        // integrator's steps are leapfrog steps of their sub-steps' durations, fused alike.
        while (!stop && iteration < sim_cfg.iterations) {
            for (size_t k = 0; k < sub_steps.size(); k++) {
                const double drift = sub_steps[k] * timestep;
                const double kick = velocity_lag + 0.5 * drift;
                step(kick, drift, extra_kick(kick, k == 0));
                extra_known = false;
                velocity_lag = 0.5 * drift;
            }
            post_iteration();
        }
        if (velocity_lag > 0.0) {
            const double extra = closing_extra_kick();
            step(velocity_lag, 0.0, extra);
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

void Simulation::post_iteration() {
    stats_update_rate_limiter.try_call(std::bind(&Simulation::update_stats, this));
    timestep = requested_timestep.load(std::memory_order::relaxed);
    iteration++;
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
        sf::Vector3<double>* reactions) const {
    std::fill(acc + first, acc + last, sf::Vector3<double>());
    if (all_pairs_relativity) {
        assert(first == 0 && last == bodies.n);
        add_all_pairs_relativity(all_pairs, bodies, epsilon_squared, velocity_lag, extra_lag, acc);
    }
    for (size_t s = 0; s < extra_sources.size(); s++) {
        const Source& source = extra_sources[s];
        Vec reaction{};
        if (source.relativistic) {
            reaction = reaction
                       + (extra_lag == 0.0 ? add_relativity<false>(source, bodies, first, last,
                                                     velocity_lag, extra_lag, acc)
                                           : add_relativity<true>(source, bodies, first, last,
                                                     velocity_lag, extra_lag, acc));
        }
        if (source.degree > 0) {
            reaction = reaction + add_zonal_to_degree(source, bodies, first, last, acc);
        }
        reactions[s] = {reaction.x, reaction.y, reaction.z};
    }
}

void Simulation::add_extra_reactions(sf::Vector3<double>* acc,
        const sf::Vector3<double>* reactions, uint32_t slices) const {
    for (uint32_t slice = 0; slice < slices; slice++) {
        for (size_t s = 0; s < extra_sources.size(); s++) {
            acc[extra_sources[s].index] += reactions[slice * extra_sources.size() + s];
        }
    }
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
    stats.simulated_elapsed_s += iter_delta * timestep;
}
