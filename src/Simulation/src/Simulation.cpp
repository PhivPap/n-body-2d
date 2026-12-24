#include "Simulation/Simulation.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <random>
#include <span>
#include <utility>

#include "Constants/Constants.hpp"
#include "Logger/Distance.hpp"
#include "Logger/Logger.hpp"


namespace {
// The fourth-order integrator's sub-steps, as fractions of the step: Yoshida's (1990) symmetric
// composition of three leapfrog steps, w1 = 1 / (2 - 2^(1/3)), w0 = 1 - 2 w1, w1 (the middle one
// goes back in time, by 1.7 steps)
constexpr double YOSHIDA_W1 = 1.0 / (2.0 - 1.25992104989487316477);
constexpr std::array<double, 3> FOURTH_ORDER{YOSHIDA_W1, 1.0 - 2.0 * YOSHIDA_W1, YOSHIDA_W1};
constexpr std::array<double, 1> LEAPFROG{1.0};
}  // namespace


Simulation::Simulation(const Config::Simulation& sim_cfg, Bodies& bodies,
        const std::vector<Config::IndexedBodyData>& body_data)
        : sim_cfg(sim_cfg), bodies(bodies),
          epsilon_squared(std::max(
                  std::pow(compute_plummer_softening(bodies, sim_cfg), 2),
                  Constants::Simulation::MIN_EPSILON_SQUARED)),
          extra_forces(sim_cfg, bodies, body_data, epsilon_squared),
          requested_timestep(sim_cfg.timestep), timestep(sim_cfg.timestep),
          cadence(extra_forces.act() ? sim_cfg.realism.extra_force_interval : 0) {}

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

std::vector<Config::IndexedBodyData> Simulation::body_data_now(
        std::vector<Config::IndexedBodyData> body_data) const {
    return extra_forces.body_data_now(std::move(body_data), positions_time);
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
                take_step(kick, drift, cadence.step(kick, velocity_lag, timestep, k == 0));
                velocity_lag = 0.5 * drift;
                positions_time += drift;
            }
            positions_time = counted_from + static_cast<double>(++counted_steps) * timestep;
            post_iteration();
        }
        if (velocity_lag > 0.0) {
            take_step(velocity_lag, 0.0, cadence.synchronize(velocity_lag));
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

// A step(), before which the extra forces' sources are brought to the positions' time if it
// evaluates them, and whose extra kick their spins take too
void Simulation::take_step(double kick, double drift, const Cadence::Kick& extra) {
    if (extra.evaluate) {
        extra_forces.prepare(positions_time, velocity_lag, extra.lag);
    }
    step(kick, drift, extra);
    extra_forces.kick_spins(extra.kick, extra.opens_block);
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
