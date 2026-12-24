#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>
#include <numbers>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>

#include "Check.hpp"
#include "Logger/Logger.hpp"
#include "Simulation/AllPairs.hpp"
#include "Simulation/BarnesHut.hpp"
#ifdef NBODY_CUDA
#include "Simulation/BarnesHutCuda.hpp"
#endif

using SimType = Config::Simulation::SimType;
using Vector = sf::Vector3<double>;


namespace {
constexpr double G = Constants::Simulation::G;
constexpr double SOLAR_MASS = 2e30;  // kg

// The random systems: a thousand stars spread over a thick disk, softened to a fifth of their mean
// spacing, with steps of about a thousandth of the disk's dynamical time
constexpr double DISK_RADIUS = 1e13;  // m
constexpr double SOFTENING = 1e11;    // m
constexpr double TIMESTEP = 1e5;      // s

// The GPU sums the pulls of a universe's bodies with a mass directly, without its tree, while they
// are at most BarnesHutCuda::DIRECT_MASSIVE_MAX (256): of these many stars, or planets with three
// moons each, it builds its tree
constexpr uint32_t TREE_STARS = 300;
constexpr int TREE_PLANETS = 80;
#ifdef NBODY_CUDA
static_assert(TREE_STARS > BarnesHutCuda::DIRECT_MASSIVE_MAX
              && 4 * TREE_PLANETS > BarnesHutCuda::DIRECT_MASSIVE_MAX);
#endif

// The extra forces are evaluated every so many steps: test-simulation's third argument, 1 by default
uint32_t extra_force_interval = 1;
// With the fourth-order integrator: a fourth argument of 4
bool fourth_order = false;

// `iterations` steps of `timestep`, with theta = 0.5, no softening, one thread, every extra force
// but relativity between all pairs at extra_force_interval, and the integrator of fourth_order
Config::Simulation sim_config(SimType simtype, double timestep, uint64_t iterations) {
    return {.timestep = timestep, .iterations = iterations, .simtype_str = "", .simtype = simtype,
            .theta = 0.5, .softening_factor = std::nullopt, .softening_length_m = 0.0,
            .threads = 1, .realism = {.relativity = true, .all_pairs_relativity = false,
                                  .oblateness = true, .precessing_poles = true, .tesseral = true,
                                  .tides = true, .fourth_order = fourth_order,
                                  .extra_force_interval = extra_force_interval}};
}

std::unique_ptr<Simulation> create_sim(const Config::Simulation& cfg, Bodies& bodies,
        const std::vector<Config::IndexedBodyData>& body_data) {
    switch (cfg.simtype) {
    case SimType::ALL_PAIRS:
        return std::make_unique<AllPairsSim>(cfg, bodies, body_data);
    case SimType::BARNES_HUT:
        return std::make_unique<BarnesHut>(cfg, bodies, body_data);
    case SimType::BARNES_HUT_GPU:
#ifdef NBODY_CUDA
        return std::make_unique<BarnesHutCuda>(cfg, bodies, body_data);
#endif
        break;
    }
    throw std::runtime_error("Algorithm not built");
}

// Runs the simulation of `bodies` until it finished
void simulate(const Config::Simulation& cfg, Bodies& bodies,
        const std::vector<Config::IndexedBodyData>& body_data = {}) {
    const std::unique_ptr<Simulation> sim = create_sim(cfg, bodies, body_data);
    sim->run();
    while (!sim->is_finished()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    sim->pause();
    sim->rethrow_error();
}

// A random direction
Vector isotropic(std::mt19937_64& rng) {
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    const double cos_theta = 2.0 * uniform(rng) - 1.0;
    const double sin_theta = std::sqrt(1.0 - cos_theta * cos_theta);
    const double phi = 2 * std::numbers::pi * uniform(rng);
    return {sin_theta * std::cos(phi), sin_theta * std::sin(phi), cos_theta};
}

// `n` stars of 0.5 to 1.5 solar masses spread over a disk a tenth as thick as it is wide, moving
// in random directions at up to the circular speed at its edge
Bodies random_bodies(uint32_t n, uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    const double max_speed = std::sqrt(G * n * SOLAR_MASS / DISK_RADIUS);
    std::vector<std::string> id;
    std::vector<double> mass;
    std::vector<Vector> pos, vel;
    for (uint32_t i = 0; i < n; i++) {
        id.push_back(std::to_string(i));
        mass.push_back((0.5 + uniform(rng)) * SOLAR_MASS);
        const double r = DISK_RADIUS * std::sqrt(uniform(rng));
        const double phi = 2 * std::numbers::pi * uniform(rng);
        pos.emplace_back(r * std::cos(phi), r * std::sin(phi),
                0.1 * DISK_RADIUS * (uniform(rng) - 0.5));
        const double speed = max_speed * uniform(rng);
        vel.push_back(speed * isotropic(rng));
    }
    return Bodies(std::move(id), std::move(mass), std::move(pos), std::move(vel));
}

// `n` stars of a solar mass at rest, in a Plummer sphere of scale radius DISK_RADIUS / 4 (cut
// off at 12 of them): a dense core and a sparse halo, as deep a tree as any axis gives
Bodies plummer_sphere(uint32_t n, uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::uniform_real_distribution<double> mass_fraction(0.0, 0.99);
    std::vector<std::string> id;
    std::vector<Vector> pos;
    for (uint32_t i = 0; i < n; i++) {
        id.push_back(std::to_string(i));
        const double r = 0.25 * DISK_RADIUS
                         / std::sqrt(std::pow(mass_fraction(rng), -2.0 / 3.0) - 1.0);
        pos.push_back(r * isotropic(rng));
    }
    return Bodies(std::move(id), std::vector<double>(n, SOLAR_MASS), std::move(pos),
            std::vector<Vector>(n));
}

// A star with `planets` planets 0.4 to 40 AU away in all directions, each with three moons 1e7 to
// 2e9 m from it, at rest: groups of 32 consecutive bodies span the system, while a moon is a
// millionth of it from its planet. Among `particles` small bodies 0.3 to 45 AU from the star, if
// any: every 50th an asteroid of 1e15 to 1e20 kg, alone among them, the others massless.
Bodies moon_system(uint64_t seed, uint32_t particles = 0, int planets = 10) {
    constexpr double AU = 1.496e11;  // m
    std::mt19937_64 rng(seed);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    std::vector<std::string> id = {"star"};
    std::vector<double> mass = {SOLAR_MASS};
    std::vector<Vector> pos = {Vector()};
    for (int planet = 0; planet < planets; planet++) {
        const Vector at = 0.4 * AU * std::pow(100.0, uniform(rng)) * isotropic(rng);
        id.push_back("planet-" + std::to_string(planet));
        mass.push_back(1e24 * std::pow(1e3, uniform(rng)));
        pos.push_back(at);
        for (int moon = 0; moon < 3; moon++) {
            id.push_back("moon-" + std::to_string(planet) + "-" + std::to_string(moon));
            mass.push_back(1e18 * std::pow(1e5, uniform(rng)));
            pos.push_back(at + 1e7 * std::pow(200.0, uniform(rng)) * isotropic(rng));
        }
    }
    for (uint32_t i = 0; i < particles; i++) {
        id.push_back("particle-" + std::to_string(i));
        mass.push_back(i % 50 == 0 ? 1e15 * std::pow(1e5, uniform(rng)) : 0.0);
        pos.push_back(0.3 * AU * std::pow(150.0, uniform(rng)) * isotropic(rng));
    }
    const size_t n = id.size();
    return Bodies(std::move(id), std::move(mass), std::move(pos), std::vector<Vector>(n));
}

// A relativistic star of 10 solar masses, an oblate planet 1e9 m away with three moons, and 1000
// asteroids of 1e18 to 1e20 kg around the star, every 5th massless, with the Bodies section's
// entries of the star and the planet: the 1PN term changes the asteroids' pulls by up to 1e-4, the
// harmonics the moons' by up to 4e-3
std::pair<Bodies, std::vector<Config::IndexedBodyData>> extra_force_system() {
    constexpr double STAR = 10 * SOLAR_MASS, PLANET = 2e27, RADIUS = 7e7;
    std::mt19937_64 rng(11);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    const Vector planet_at(1e9, 0.0, 0.0);
    const Vector planet_vel(0.0, std::sqrt(G * STAR / 1e9), 0.0);
    std::vector<std::string> id = {"star", "planet"};
    std::vector<double> mass = {STAR, PLANET};
    std::vector<Vector> pos = {{}, planet_at};
    std::vector<Vector> vel = {{}, planet_vel};
    for (int k = 0; k < 3; k++) {
        const Vector offset = RADIUS * (2.0 + 3.0 * k) * isotropic(rng);
        id.push_back("moon-" + std::to_string(k));
        mass.push_back(1e23);
        pos.push_back(planet_at + offset);
        vel.push_back(planet_vel
                      + std::sqrt(G * PLANET / offset.length())
                                * offset.cross(isotropic(rng)).normalized());
    }
    for (int k = 0; k < 1000; k++) {
        const Vector at = 1e9 * (0.3 + 3.0 * uniform(rng)) * isotropic(rng);
        id.push_back("asteroid-" + std::to_string(k));
        mass.push_back(k % 5 == 0 ? 0.0 : 1e18 * std::pow(100.0, uniform(rng)));
        pos.push_back(at);
        vel.push_back(std::sqrt(G * STAR / at.length()) * at.cross(isotropic(rng)).normalized());
    }
    return {Bodies(std::move(id), std::move(mass), std::move(pos), std::move(vel)),
            {{.index = 0, .data = {.radius_m = 3e4, .relativistic = true, .zonal = {},
                                  .pole = std::nullopt}},
                    {.index = 1, .data = {.radius_m = RADIUS, .relativistic = false,
                                         .zonal = {1.5e-2, 1e-4, -6e-4},
                                         .pole = Vector(0.1, 0.4, 1.0)}}}};
}

// `bodies` and `others` in one universe
Bodies joined(const Bodies& bodies, const Bodies& others) {
    std::vector<std::string> id;
    std::vector<double> mass;
    std::vector<Vector> pos, vel;
    for (const Bodies* part : {&bodies, &others}) {
        for (uint64_t i = 0; i < part->n; i++) {
            id.push_back(part->id(i));
            mass.push_back(part->mass(i));
            pos.push_back(part->pos(i));
            vel.push_back(part->vel(i));
        }
    }
    return Bodies(std::move(id), std::move(mass), std::move(pos), std::move(vel));
}

// The total momentum, and the sum of the momenta's sizes
std::pair<Vector, double> momentum(const Bodies& bodies) {
    Vector total;
    double scale = 0.0;
    for (uint64_t k = 0; k < bodies.n; k++) {
        total += bodies.mass(k) * bodies.vel(k);
        scale += bodies.mass(k) * bodies.vel(k).length();
    }
    return {total, scale};
}

bool all_finite(const Bodies& bodies) {
    for (uint64_t i = 0; i < bodies.n; i++) {
        if (!std::isfinite(bodies.pos(i).x) || !std::isfinite(bodies.pos(i).y)
                || !std::isfinite(bodies.pos(i).z) || !std::isfinite(bodies.vel(i).x)
                || !std::isfinite(bodies.vel(i).y) || !std::isfinite(bodies.vel(i).z)) {
            return false;
        }
    }
    return true;
}

// Largest difference of the positions, and of the velocities, of the bodies `first` to `last` - 1
// of two runs from `initial`, relative to their largest change in position, and in velocity, in
// the reference run
double relative_difference(const Bodies& initial, const Bodies& reference, const Bodies& bodies,
        uint64_t first, uint64_t last) {
    double pos_diff = 0.0, pos_change = 0.0, vel_diff = 0.0, vel_change = 0.0;
    for (uint64_t i = first; i < last; i++) {
        pos_diff = std::max(pos_diff, (bodies.pos(i) - reference.pos(i)).length());
        pos_change = std::max(pos_change, (reference.pos(i) - initial.pos(i)).length());
        vel_diff = std::max(vel_diff, (bodies.vel(i) - reference.vel(i)).length());
        vel_change = std::max(vel_change, (reference.vel(i) - initial.vel(i)).length());
    }
    return std::max(pos_diff / pos_change, vel_diff / vel_change);
}

// Of all the bodies
double relative_difference(const Bodies& initial, const Bodies& reference, const Bodies& bodies) {
    return relative_difference(initial, reference, bodies, 0, initial.n);
}

// Relative error of the acceleration that one step of `timestep` from rest gave body `i` of
// `bodies` (its velocity over the timestep) against the exact sum with the same softening
double force_error(const Bodies& initial, const Bodies& bodies, double timestep, double softening,
        uint64_t i) {
    Vector exact;
    for (uint64_t j = 0; j < initial.n; j++) {
        if (j != i) {
            const Vector diff = initial.pos(j) - initial.pos(i);
            const double softened_dist_sq = diff.lengthSquared() + softening * softening;
            exact += G * initial.mass(j) / (softened_dist_sq * std::sqrt(softened_dist_sq)) * diff;
        }
    }
    return (bodies.vel(i) / timestep - exact).length() / exact.length();
}

// Every body's, smallest first
std::vector<double> force_errors(const Bodies& initial, const Bodies& bodies, double timestep,
        double softening) {
    std::vector<double> errors;
    for (uint64_t i = 0; i < initial.n; i++) {
        errors.push_back(force_error(initial, bodies, timestep, softening, i));
    }
    std::sort(errors.begin(), errors.end());
    return errors;
}

// A massless probe on a circular orbit around a star, inclined by 30 degrees, at 300 steps per
// orbit, both moving along at the orbital speed. Leapfrog's orbit is circular again after whole
// orbits (eccentricity 5e-7 after 20, while velocities half a step behind the positions would give
// 1e-2), in its plane: to the 1e-9 degrees printed on the CPU, while the GPU's single precision
// pulls on the probe tilt it by 7e-7 (by 2e-7 to 1.4e-6 at 280 to 400 steps an orbit).
void test_orbit(SimType simtype) {
    constexpr double RADIUS = 1.5e11;  // m
    constexpr double INCLINATION = 30.0;  // degrees, about the x axis
    constexpr uint64_t STEPS_PER_ORBIT = 300, ORBITS = 20;
    const double speed = std::sqrt(G * SOLAR_MASS / RADIUS);
    const double period = 2 * std::numbers::pi * RADIUS / speed;
    const double cos_i = std::cos(INCLINATION * std::numbers::pi / 180.0);
    const double sin_i = std::sin(INCLINATION * std::numbers::pi / 180.0);
    Bodies bodies({"star", "probe"}, {SOLAR_MASS, 0.0}, {{0.0, 0.0, 0.0}, {RADIUS, 0.0, 0.0}},
            {{speed, 0.0, 0.0}, {speed, speed * cos_i, speed * sin_i}});
    simulate(sim_config(simtype, period / STEPS_PER_ORBIT, STEPS_PER_ORBIT * ORBITS), bodies);

    const Vector r = bodies.pos(1) - bodies.pos(0);
    const Vector v = bodies.vel(1) - bodies.vel(0);
    const Vector h = r.cross(v);
    const double eccentricity = (v.cross(h) / (G * SOLAR_MASS) - r / r.length()).length();
    const double inclination = std::acos(h.z / h.length()) * 180.0 / std::numbers::pi;
    fmt::println("Eccentricity after {} orbits: {:.3g}, inclination {:.9f} degrees", ORBITS,
            eccentricity, inclination);
    CHECK(eccentricity < 1e-5);
    CHECK_NEAR(inclination, INCLINATION, simtype == SimType::BARNES_HUT_GPU ? 1e-5 : 1e-6);
    // The star moved for the whole time
    const double distance = speed * period * ORBITS;
    CHECK_NEAR(bodies.pos(0).x, distance, 1e-9 * distance);
}

// With theta = 0 the trees open every node, so they sum the same pulls as All Pairs, and the extra
// forces are the same on every backend
void test_agreement(SimType simtype) {
    // Of a run from `initial` to All Pairs'
    const auto difference = [simtype](const Bodies& initial, Config::Simulation reference_cfg,
            const std::vector<Config::IndexedBodyData>& body_data) {
        reference_cfg.theta = 0.0;
        Bodies reference = initial;
        simulate(reference_cfg, reference, body_data);
        Config::Simulation cfg = reference_cfg;
        cfg.simtype = simtype;
        cfg.threads = 2;
        Bodies bodies = initial;
        simulate(cfg, bodies, body_data);
        CHECK(all_finite(bodies));
        return relative_difference(initial, reference, bodies);
    };
    Config::Simulation cfg = sim_config(SimType::ALL_PAIRS, TIMESTEP, 20);
    cfg.softening_length_m = SOFTENING;
    const double newtonian = difference(random_bodies(1000, 1), cfg, {});
    const auto [system, body_data] = extra_force_system();
    const double extra = difference(system, sim_config(SimType::ALL_PAIRS, 20.0, 200), body_data);
    // TREE_PLANETS planets' moons (test_moons()) falling from rest for two seconds, their planets
    // oblate, whose harmonics pull the closest moons a twentieth as much again: the GPU kicks
    // them in its pass over the bodies of spread out groups
    const Bodies moons = moon_system(7, 0, TREE_PLANETS);
    std::vector<Config::IndexedBodyData> oblate;
    for (uint64_t i = 0; i < moons.n; i++) {
        if (moons.id(i).starts_with("planet")) {
            oblate.push_back({.index = i, .data = {.radius_m = 5e6, .relativistic = false,
                                                  .zonal = {0.1}, .pole = Vector(0.3, 0.0, 1.0)}});
        }
    }
    const double spread = difference(moons, sim_config(SimType::ALL_PAIRS, 0.1, 20), oblate);
    // The CPU tree only differs by rounding (1e-13, 7e-13 with extra forces). The GPU tree sums
    // single precision forces, between positions relative to its groups' first bodies: it differs
    // by 6e-7, while theta = 0.1 already makes 1.6e-5, and by 4.4e-6 with extra forces, 4.9e-6
    // without them: the asteroids closest to the star go round it 4 times, at 45 steps an orbit,
    // and fall behind or ahead. Without the extra forces it differs by 4e-3, with the 1PN term's
    // velocities lagging by 7e-3, without the reactions by 3e-4, and with J2 alone by 1.8e-5.
    const bool gpu = simtype == SimType::BARNES_HUT_GPU;
    const double tolerance = gpu ? 1e-6 : 1e-9;
    const double extra_tolerance = gpu ? 1e-5 : 1e-9;
    fmt::println("Difference to All Pairs: {:.3g} (tolerance {:g}), {:.3g} with extra forces, "
            "{:.3g} with oblate planets' moons (tolerance {:g})", newtonian, tolerance, extra,
            spread, extra_tolerance);
    CHECK(newtonian < tolerance);
    CHECK(extra < extra_tolerance);
    CHECK(spread < extra_tolerance);
}

// Runs the simulation of `bodies` until it finished, pausing it every 200 microseconds and, if
// `timesteps` are given, setting the next of them while it is paused. Returns the pauses that
// interrupted the run.
uint32_t simulate_paused(const Config::Simulation& cfg, Bodies& bodies,
        const std::vector<Config::IndexedBodyData>& body_data,
        const std::vector<double>& timesteps = {}) {
    uint32_t pauses = 0;
    const std::unique_ptr<Simulation> sim = create_sim(cfg, bodies, body_data);
    sim->run();
    while (!sim->is_finished()) {
        std::this_thread::sleep_for(std::chrono::microseconds(200));
        sim->pause();
        if (!sim->is_finished()) {
            if (!timesteps.empty()) {
                sim->set_timestep(timesteps[pauses % timesteps.size()]);
            }
            pauses++;
        }
        sim->run();
    }
    sim->pause();
    sim->rethrow_error();
    return pauses;
}

// Pausing brings the velocities in sync with half a kick and resuming starts with the other half,
// so a run that is paused many times only differs from an uninterrupted one by rounding. So does a
// run with extra forces (extra_force_system()), every few steps too: a pause kicks by them for the
// part of their block that elapsed, which resuming takes back by the same accelerations, and the
// block goes on. Evaluated again on resuming, from the synchronized velocities rather than those
// that the 1PN term synchronizes by its source's pull alone, they made 6e-7 at every interval.
void test_pause(SimType simtype) {
    const auto difference = [](const Bodies& initial, Config::Simulation cfg,
            const std::vector<Config::IndexedBodyData>& body_data) {
        cfg.threads = 2;
        Bodies uninterrupted = initial;
        simulate(cfg, uninterrupted, body_data);
        Bodies bodies = initial;
        const uint32_t pauses = simulate_paused(cfg, bodies, body_data);
        CHECK(pauses >= 10);
        CHECK(all_finite(bodies));
        return std::pair(relative_difference(initial, uninterrupted, bodies), pauses);
    };
    Config::Simulation cfg = sim_config(simtype, TIMESTEP, 300);
    cfg.softening_length_m = SOFTENING;
    const auto [newtonian, pauses] = difference(random_bodies(1000, 2), cfg, {});
    const auto [system, body_data] = extra_force_system();
    const auto [extra, extra_pauses] =
            difference(system, sim_config(simtype, 20.0, 300), body_data);
    fmt::println("Difference after {} pauses: {:.3g}; with extra forces every {} steps, after {} "
            "pauses: {:.3g}", pauses, newtonian, extra_force_interval, extra_pauses, extra);
    CHECK(newtonian < 1e-9);
    CHECK(extra < 1e-9);
}

bool same_positions(const Bodies& a, const Bodies& b) {
    return a.n == b.n && std::equal(a.pos_data(), a.pos_data() + a.n, b.pos_data());
}

bool same_velocities(const Bodies& a, const Bodies& b) {
    return a.n == b.n && std::equal(a.vel_data(), a.vel_data() + a.n, b.vel_data());
}

// In step with its user, the simulation waits at each target it is given, still running, and what
// it waits for changes nothing: at each, `bodies` has the positions of a run that ends there, and
// stays as it is, and the run ends in the state of one that never waited, all to the last bit. Of a
// thousand stars (the GPU's tree), of fifty (its direct sums) and with extra forces.
void test_lockstep(SimType simtype) {
    using std::chrono::milliseconds;
    const auto check = [](const Bodies& initial, Config::Simulation cfg,
            const std::vector<Config::IndexedBodyData>& body_data) {
        cfg.threads = 2;
        Bodies bodies = initial;
        const std::unique_ptr<Simulation> sim = create_sim(cfg, bodies, body_data);
        sim->set_target(0);
        sim->run();
        for (const uint64_t target : {0, 1, 2, 17, 17, 40}) {
            sim->set_target(target);
            CHECK(sim->wait_for_target());
            CHECK(sim->get_state() == Simulation::State::RUNNING && !sim->is_finished());
            CHECK(sim->get_stats().iteration == target);
            Bodies there = initial;
            Config::Simulation shorter = cfg;
            shorter.iterations = target;
            simulate(shorter, there, body_data);
            CHECK(same_positions(bodies, there));
            const Bodies then = bodies;
            std::this_thread::sleep_for(milliseconds(2));
            CHECK(same_positions(bodies, then) && same_velocities(bodies, then));
        }
        sim->set_target(std::nullopt);
        CHECK(!sim->wait_for_target() && sim->is_finished());  // no target, but the end
        sim->pause();
        sim->rethrow_error();
        Bodies uninterrupted = initial;
        simulate(cfg, uninterrupted, body_data);
        CHECK(same_positions(bodies, uninterrupted) && same_velocities(bodies, uninterrupted));
    };
    Config::Simulation cfg = sim_config(simtype, TIMESTEP, 60);
    cfg.softening_length_m = SOFTENING;
    check(random_bodies(1000, 2), cfg, {});
    check(random_bodies(50, 3), cfg, {});
    const auto [system, body_data] = extra_force_system();
    check(system, sim_config(simtype, 20.0, 60), body_data);

    // A body at 1 m/s, whose x is the time: a timestep set at a target is that of the next step,
    // and a run that is past a target set late stops where it is
    Bodies probe({"probe"}, {0.0}, {{}}, {{1.0, 0.0, 0.0}});
    const std::unique_ptr<Simulation> sim =
            create_sim(sim_config(simtype, 1.0, 1'000'000'000), probe, {});
    const auto waits_at = [&probe, &sim](double time) {
        return sim->wait_for_target() && std::abs(probe.pos(0).x - time) < 1e-3
               && sim->get_stats().simulated_elapsed_s == time;
    };
    sim->set_target(10);
    CHECK(!sim->wait_for_target());  // paused, it isn't going there
    sim->run();
    CHECK(waits_at(10.0));
    sim->set_timestep(2.0);
    sim->set_target(15);
    CHECK(waits_at(20.0));
    // Paused at a target and run again, it is still there
    sim->pause();
    CHECK(!sim->wait_for_target());
    sim->run();
    CHECK(waits_at(20.0));
    sim->set_target(std::nullopt);
    std::this_thread::sleep_for(milliseconds(20));
    sim->set_target(15);
    CHECK(sim->wait_for_target() && sim->get_stats().iteration > 15);
    CHECK(waits_at(2.0 * static_cast<double>(sim->get_stats().iteration) - 10.0));
    sim->pause();
    sim->rethrow_error();
}

// The simulated time in the stats is that of the positions, each step counted at its own timestep:
// a massless body moving at 1 m/s, whose x is the time, paused every 20 ms with the timestep set to
// 1 and 2 s in turn, gives at each pause the iteration and time of the stats' last update (every
// 8 ms). Counted as the steps since the last update times the timestep then, those before a pause
// at the timestep after it, the time was off by 7e-2 of itself.
void test_stats(SimType simtype) {
    Bodies bodies({"probe"}, {0.0}, {{}}, {{1.0, 0.0, 0.0}});
    const std::unique_ptr<Simulation> sim =
            create_sim(sim_config(simtype, 1.0, 1'000'000'000), bodies, {});
    double time = 0.0, timestep = 1.0;
    uint64_t iteration = 0;
    double worst = 0.0;  // relative error
    uint32_t checked = 0;
    for (int pause = 0; pause < 20; pause++) {
        sim->run();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        sim->pause();
        const Simulation::Stats stats = sim->get_stats();
        // Updated since the last pause: its steps since are all of `timestep`
        if (stats.iteration >= iteration && stats.iteration > 0) {
            const double expected =
                    time + static_cast<double>(stats.iteration - iteration) * timestep;
            worst = std::max(worst, std::abs(stats.simulated_elapsed_s / expected - 1.0));
            checked++;
        }
        iteration += std::llround((bodies.pos(0).x - time) / timestep);
        time = bodies.pos(0).x;
        timestep = 3.0 - timestep;
        sim->set_timestep(timestep);
    }
    sim->rethrow_error();
    fmt::println("The stats' simulated time at {} pauses: within {:.3g} of the positions'",
            checked, worst);
    CHECK(checked >= 10);
    CHECK(worst < 1e-15);
}

// While the simulation runs, `bodies` follows it: the window draws the positions it finds there,
// read without locking. TREE_STARS bodies a thousand kilometres apart along x, moving along y at
// 1 m/s in steps of a second, so that a body's y is the steps its position has made: polled every
// 2 ms until ADVANCES polls have found them further on (at most POLLS_MAX: under
// compute-sanitizer a GPU step takes tens of milliseconds, and most polls find none), every body
// is where it started but for a whole number of steps along y, no fewer than at the poll before.
// With masses of a kilogram, which move them by nothing that shows (the GPU builds its tree of
// them, and copies them back from its sorted order), and without (it sums directly).
void test_live(SimType simtype) {
    constexpr double SPACING = 1e6;
    constexpr uint32_t ADVANCES = 25, POLLS_MAX = 5000;
    for (const double body_mass : {1.0, 0.0}) {
        std::vector<std::string> id;
        std::vector<Vector> pos;
        for (uint32_t i = 0; i < TREE_STARS; i++) {
            id.push_back(std::to_string(i));
            pos.emplace_back(i * SPACING, 0.0, 0.0);
        }
        Bodies bodies(std::move(id), std::vector<double>(TREE_STARS, body_mass), std::move(pos),
                std::vector<Vector>(TREE_STARS, Vector(0.0, 1.0, 0.0)));
        const std::unique_ptr<Simulation> sim =
                create_sim(sim_config(simtype, 1.0, 1'000'000'000), bodies, {});
        std::vector<double> steps(TREE_STARS, 0.0);
        uint32_t out_of_place = 0, advances = 0, polls = 0;
        sim->run();
        while (advances < ADVANCES && polls < POLLS_MAX) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            polls++;
            bool advanced = false;
            for (uint32_t i = 0; i < TREE_STARS; i++) {
                const Vector at = bodies.pos(i);
                out_of_place += !(std::abs(at.x - i * SPACING) < 1e-3 && std::abs(at.z) < 1e-3
                                  && std::abs(at.y - std::round(at.y)) < 1e-3
                                  && at.y >= steps[i] - 1e-3);
                advanced |= at.y > steps[i] + 0.5;
                steps[i] = std::max(steps[i], at.y);
            }
            advances += advanced;
        }
        sim->pause();
        sim->rethrow_error();
        // Paused, they are all at the same step
        for (uint32_t i = 0; i < TREE_STARS; i++) {
            out_of_place += !(std::abs(bodies.pos(i).y - bodies.pos(0).y) < 1e-3
                              && bodies.pos(i).y >= steps[i] - 1e-3);
        }
        fmt::println("Bodies of {} kg polled {} times while running: {} out of place, {} polls "
                "found them further on, {:.0f} steps in all", body_mass, polls, out_of_place,
                advances, bodies.pos(0).y);
        CHECK(out_of_place == 0);
        CHECK(advances >= ADVANCES);
    }
}

// The realism options decide what of the Bodies section acts: with both off a run is the same,
// bit for bit, as without the section, and with one on as with only the entries that it models
// (in extra_force_system(), the relativistic star's or the oblate planet's)
void test_realism(SimType simtype) {
    const auto [initial, body_data] = extra_force_system();
    Config::Simulation cfg = sim_config(simtype, 20.0, 100);
    cfg.theta = 0.0;
    cfg.threads = 2;
    const auto run = [&](bool relativity, bool oblateness,
            const std::vector<Config::IndexedBodyData>& data) {
        Config::Simulation run_cfg = cfg;
        run_cfg.realism.relativity = relativity;
        run_cfg.realism.oblateness = oblateness;
        Bodies bodies = initial;
        simulate(run_cfg, bodies, data);
        return bodies;
    };
    const auto same = [](const Bodies& a, const Bodies& b) {
        for (uint64_t i = 0; i < a.n; i++) {
            if (a.pos(i) != b.pos(i) || a.vel(i) != b.vel(i)) {
                return false;
            }
        }
        return true;
    };
    const Bodies newtonian = run(true, true, {});
    const Bodies relativistic = run(true, true, {body_data[0]});
    const Bodies oblate = run(true, true, {body_data[1]});
    const Bodies both = run(true, true, body_data);
    CHECK(same(run(false, false, body_data), newtonian));
    CHECK(same(run(true, false, body_data), relativistic));
    CHECK(same(run(false, true, body_data), oblate));
    // Which they all differ from
    CHECK(!same(relativistic, newtonian) && !same(oblate, newtonian));
    CHECK(!same(both, relativistic) && !same(both, oblate));
}

// The extra forces' kicks add up to the time that elapsed, at any interval, after any number of
// steps, pauses and timestep changes. Two massless probes at rest 8 and 32 gravitational radii from
// a relativistic black hole, along x and y, feel its Newtonian pull and its 1PN term (half and an
// eighth of that, outwards) all the time: from their velocities after the run, which move them by
// 2e-12 of their distances, come the time of the Newtonian kicks, T, and of the extra ones, T_x.
void test_cadence(SimType simtype) {
    constexpr double MASS = 4e6 * SOLAR_MASS, TIMESTEP_S = 1e-8;
    constexpr double C = Constants::Simulation::SPEED_OF_LIGHT;
    const double mu = G * MASS;
    const double r_a = 8 * mu / (C * C), r_b = 32 * mu / (C * C);
    const Bodies initial({"hole", "a", "b"}, {MASS, 0.0, 0.0},
            {{0.0, 0.0, 0.0}, {r_a, 0.0, 0.0}, {0.0, r_b, 0.0}}, std::vector<Vector>(3));
    const std::vector<Config::IndexedBodyData> body_data = {
            {.index = 0, .data = {.radius_m = std::nullopt, .relativistic = true, .zonal = {},
                                 .pole = std::nullopt}}};
    // The pulls at rest, outwards
    const ExtraForces::Source source{.index = 0, .mass = MASS, .inv_mass = 1.0 / MASS, .mu = mu,
            .floor_sq = Constants::Simulation::MIN_EPSILON_SQUARED, .inv_floor = 1e50,
            .relativistic = true, .degree = 0, .radius = 0.0, .pole = {}, .zonal = {},
            .tesseral_degree = 0, .prime_meridian = {}, .spin_rate = 0.0, .axis_x = {},
            .axis_y = {}, .tide = 0.0, .time_lag = 0.0, .spin = {}};
    const double newton_a = -mu / (r_a * r_a), newton_b = -mu / (r_b * r_b);
    const double extra_a = ExtraForces::relativity({r_a, 0.0, 0.0}, {}, 0.0, source, 0.0, 0.0).x;
    const double extra_b = ExtraForces::relativity({0.0, r_b, 0.0}, {}, 0.0, source, 0.0, 0.0).y;
    // From u = newton T + extra T_x for both probes
    const auto times = [&](const Bodies& bodies) {
        const double u_a = bodies.vel(1).x, u_b = bodies.vel(2).y;
        const double det = newton_a * extra_b - extra_a * newton_b;
        return std::pair((u_a * extra_b - extra_a * u_b) / det,
                (newton_a * u_b - u_a * newton_b) / det);
    };
    const double tolerance = simtype == SimType::BARNES_HUT_GPU ? 1e-6 : 1e-10;
    Config::Simulation cfg = sim_config(simtype, TIMESTEP_S, 0);
    double worst = 0.0;  // of |T_x / T - 1|
    for (const uint32_t interval : {1u, 2u, 3u, 16u}) {
        cfg.realism.extra_force_interval = interval;
        for (const uint64_t steps : {1u, 2u, 7u, 16u, 17u, 40u}) {
            cfg.iterations = steps;
            Bodies bodies = initial;
            simulate(cfg, bodies, body_data);
            const auto [t, t_extra] = times(bodies);
            CHECK_NEAR(t, steps * TIMESTEP_S, 10 * tolerance * steps * TIMESTEP_S);
            CHECK_NEAR(t_extra / t, 1.0, tolerance);
            worst = std::max(worst, std::abs(t_extra / t - 1.0));
        }
    }
    // Paused at random steps, with timesteps of 1 and 1.7 times the first
    cfg.iterations = simtype == SimType::BARNES_HUT_GPU ? 20'000 : 200'000;
    uint32_t pauses = 0;
    for (const uint32_t interval : {3u, 16u}) {
        cfg.realism.extra_force_interval = interval;
        Bodies bodies = initial;
        pauses += simulate_paused(cfg, bodies, body_data, {1.7 * TIMESTEP_S, TIMESTEP_S});
        const auto [t, t_extra] = times(bodies);
        CHECK_NEAR(t_extra / t, 1.0, tolerance);
        worst = std::max(worst, std::abs(t_extra / t - 1.0));
    }
    fmt::println("The extra kicks' time over the Newtonian kicks': within {:.3g} of 1 (tolerance "
            "{:g}), {} pauses", worst, tolerance, pauses);
    CHECK(pauses >= 20);
}

// No bodies or a single one, massless bodies, bodies in the same place, on a line or in a plane,
// without softening: each in a universe of TREE_STARS too, of which the GPU builds its tree.
void test_degenerate(SimType simtype) {
    const Config::Simulation cfg = sim_config(simtype, 1e4, 20);

    // A single body moves straight on
    Bodies none({}, {}, {}, {});
    simulate(cfg, none);
    Bodies single({"star"}, {SOLAR_MASS}, {{1e11, -2e11, 3e11}}, {{1e3, 2e3, -3e3}});
    simulate(cfg, single);
    CHECK(single.vel(0) == Vector(1e3, 2e3, -3e3));
    CHECK_NEAR(single.pos(0).z, 3e11 - 3e3 * 1e4 * 20, 1e-3);

    // A star with two planets in the same place, a massless body on the star and two more in the
    // same place: alone, and among stars
    const Bodies alone({"star", "planet-a", "planet-b", "dust-a", "dust-b", "dust-c"},
            {SOLAR_MASS, 6e24, 6e24, 0.0, 0.0, 0.0},
            {{0.0, 0.0, 0.0}, {1.5e11, 0.0, 1e9}, {1.5e11, 0.0, 1e9}, {0.0, 0.0, 0.0},
                    {-1e11, 5e10, -2e10}, {-1e11, 5e10, -2e10}},
            {{0.0, 0.0, 0.0}, {0.0, 3e4, 1e3}, {0.0, 3e4, 1e3}, {0.0, 0.0, 0.0},
                    {1e4, 3e4, 2e3}, {1e4, 3e4, 2e3}});
    for (Bodies system : {alone, joined(alone, random_bodies(TREE_STARS, 9))}) {
        simulate(cfg, system);
        CHECK(all_finite(system));
    }

    // Massless bodies don't pull each other
    Bodies massless({"a", "b", "c"}, {0.0, 0.0, 0.0},
            {{0.0, 0.0, 0.0}, {1e11, 0.0, 1e10}, {1e11, 0.0, 1e10}},
            {{1e3, 0.0, 0.0}, {0.0, 1e3, 0.0}, {0.0, 1e3, 0.0}});
    const Bodies massless_initial = massless;
    simulate(cfg, massless);
    CHECK(all_finite(massless));
    for (uint64_t i = 0; i < massless.n; i++) {
        CHECK(massless.vel(i) == massless_initial.vel(i));
    }

    // Neither do bodies in the same place, which stay there: stars, and a massless body
    for (const uint32_t stars : {2u, TREE_STARS}) {
        std::vector<std::string> id;
        for (uint32_t i = 0; i <= stars; i++) {
            id.push_back(std::to_string(i));
        }
        std::vector<double> mass(stars + 1, SOLAR_MASS);
        mass.back() = 0.0;
        Bodies coincident(std::move(id), std::move(mass),
                std::vector<Vector>(stars + 1, Vector(1e11, -1e11, 3e10)),
                std::vector<Vector>(stars + 1));
        const Bodies coincident_initial = coincident;
        simulate(cfg, coincident);
        for (uint64_t i = 0; i < coincident.n; i++) {
            CHECK(coincident.pos(i) == coincident_initial.pos(i));
            CHECK(coincident.vel(i) == coincident_initial.vel(i));
        }
    }

    // Stars on the z axis stay exactly on it, their bounding box being a line: ten, and many as
    // far apart
    for (const uint32_t stars : {10u, TREE_STARS}) {
        Bodies line = random_bodies(stars, 3);
        for (uint64_t i = 0; i < line.n; i++) {
            line.pos(i) = Vector(0.0, 0.0, line.pos(i).z * (stars / 10));
            line.vel(i).x = line.vel(i).y = 0.0;
        }
        simulate(cfg, line);
        CHECK(all_finite(line));
        for (uint64_t i = 0; i < line.n; i++) {
            CHECK(line.pos(i).x == 0.0 && line.pos(i).y == 0.0);
            CHECK(line.vel(i).x == 0.0 && line.vel(i).y == 0.0);
        }
    }

    // Stars in the plane z = 3e10 m stay in it, their bounding box being flat. To rounding: the
    // CPU tree's centers of mass may be an ulp out of it.
    for (const uint32_t stars : {50u, TREE_STARS}) {
        Bodies plane = random_bodies(stars, 4);
        for (uint64_t i = 0; i < plane.n; i++) {
            plane.pos(i).z = 3e10;
            plane.vel(i).z = 0.0;
        }
        simulate(cfg, plane);
        CHECK(all_finite(plane));
        for (uint64_t i = 0; i < plane.n; i++) {
            CHECK_NEAR(plane.pos(i).z, 3e10, 1e-3);
        }
    }
}

// A system in the plane z = 0 stays exactly in it: every pull lies in the plane, which all three
// backends keep exactly (the trees' centers of mass too)
void test_planar(SimType simtype) {
    Bodies bodies = random_bodies(1000, 5);
    for (uint64_t i = 0; i < bodies.n; i++) {
        bodies.pos(i).z = 0.0;
        bodies.vel(i).z = 0.0;
    }
    Config::Simulation cfg = sim_config(simtype, TIMESTEP, 200);
    cfg.softening_length_m = SOFTENING;
    cfg.threads = 2;
    simulate(cfg, bodies);

    uint64_t off_plane = 0;
    for (uint64_t i = 0; i < bodies.n; i++) {
        off_plane += bodies.pos(i).z != 0.0 || bodies.vel(i).z != 0.0;
    }
    fmt::println("Bodies off the plane after {} steps: {}", cfg.iterations, off_plane);
    CHECK(all_finite(bodies));
    CHECK(off_plane == 0);
}

// Force errors at theta = 0.5 against exact sums, on a spherical system: the trees' errors guard
// their keys and geometry in all three axes, which theta = 0 can't see. The accelerations come from
// one step of a second from rest: the velocities after the closing half kick over the timestep,
// which moves no body by more than a few centimetres, 1e-12 of the softening length.
void test_accuracy(SimType simtype) {
    const Bodies initial = plummer_sphere(4096, 6);
    Config::Simulation cfg = sim_config(simtype, 1.0, 1);
    cfg.softening_length_m = SOFTENING;
    cfg.threads = 2;
    Bodies bodies = initial;
    simulate(cfg, bodies);

    const std::vector<double> errors = force_errors(initial, bodies, cfg.timestep, SOFTENING);
    const double median = errors[errors.size() / 2];
    const double p99 = errors[errors.size() * 99 / 100];
    // The CPU tree makes 3.6e-4 and 3.0e-3, the GPU tree (groups of 32 bodies, the CPU's 64)
    // 5.3e-4 and 4.5e-3. Keys or centers of mass that leave out z make 12 to 700 times more.
    const double max_median = simtype == SimType::ALL_PAIRS ? 1e-12 : 1e-3;
    const double max_p99 = simtype == SimType::ALL_PAIRS ? 1e-12 : 1e-2;
    fmt::println("Force errors: median {:.3g}, 99th percentile {:.3g} (tolerances {:g}, {:g})",
            median, p99, max_median, max_p99);
    CHECK(all_finite(bodies));
    CHECK(median < max_median);
    CHECK(p99 < max_p99);
}

// Moons close to their planets in a sparse system, without softening: theta = 0 gives every pull
// to rounding. One step of a microsecond from rest, which moves no body by more than 1e-12 m (a
// millisecond's moved some by an ulp of their positions, 3e-12 out). The GPU sums ten planets'
// system (41 bodies) directly, in double precision, and builds its tree of TREE_PLANETS': in
// single precision relative to the separation, although its groups of consecutive bodies span the
// system (their separations relative to the group's size put the moons' pulls 3e-2 out).
void test_moons(SimType simtype) {
    const auto largest_error = [simtype](const Bodies& initial) {
        Config::Simulation cfg = sim_config(simtype, 1e-6, 1);
        cfg.theta = 0.0;
        Bodies bodies = initial;
        simulate(cfg, bodies);
        CHECK(all_finite(bodies));
        return force_errors(initial, bodies, cfg.timestep, 0.0).back();
    };
    const double few = largest_error(moon_system(7));
    const double many = largest_error(moon_system(7, 0, TREE_PLANETS));
    const double tolerance = simtype == SimType::BARNES_HUT_GPU ? 1e-5 : 1e-12;
    fmt::println("Largest force error: {:.3g} (tolerance 1e-12), with {} planets {:.3g} "
            "(tolerance {:g})", few, TREE_PLANETS, many, tolerance);
    CHECK(few < 1e-12);
    CHECK(many < tolerance);
}

// Massless particles pull nothing, so the trees skip their cells. At theta = 0 every body still
// feels exactly the pulls of the star, the planets, the moons and the asteroids among them (down to
// 5e-16 of the star's mass). One step of a microsecond from rest, as in test_moons(), with as many
// planets as the GPU builds its tree of.
void test_particles(SimType simtype) {
    const Bodies initial = moon_system(8, 5000, TREE_PLANETS);
    Config::Simulation cfg = sim_config(simtype, 1e-6, 1);
    cfg.theta = 0.0;
    cfg.threads = 2;
    Bodies bodies = initial;
    simulate(cfg, bodies);

    const double max_error = force_errors(initial, bodies, cfg.timestep, 0.0).back();
    // On the GPU a moon among the particles is 6e-4 out: its group of consecutive bodies, a few
    // hundred times wider than the moon's distance from its planet, isn't spread out enough to be
    // retried (see test_moons()), so its separation keeps single precision relative to the group
    // only (with ten planets, which the GPU then summed through its tree too, 2e-5). Leaving out
    // the moons' pulls makes 3e-2 to 1, the asteroids' alone 7e-8.
    const double tolerance = simtype == SimType::BARNES_HUT_GPU ? 2e-3 : 1e-12;
    fmt::println("Largest force error: {:.3g} (tolerance {:g})", max_error, tolerance);
    CHECK(all_finite(bodies));
    CHECK(max_error < tolerance);
}

#ifdef NBODY_CUDA
// `bodies` with those from index `first` on without a mass
Bodies without_masses(Bodies bodies, uint64_t first) {
    for (uint64_t i = first; i < bodies.n; i++) {
        bodies.mass(i) = 0.0;
    }
    return bodies;
}

// `bodies` with its first `count` after the others, and their entries of the Bodies section
std::pair<Bodies, std::vector<Config::IndexedBodyData>> first_last(const Bodies& bodies,
        std::vector<Config::IndexedBodyData> body_data, uint64_t count) {
    std::vector<std::string> id;
    std::vector<double> mass;
    std::vector<Vector> pos, vel;
    for (uint64_t k = 0; k < bodies.n; k++) {
        const uint64_t i = (k + count) % bodies.n;
        id.push_back(bodies.id(i));
        mass.push_back(bodies.mass(i));
        pos.push_back(bodies.pos(i));
        vel.push_back(bodies.vel(i));
    }
    for (Config::IndexedBodyData& entry : body_data) {
        entry.index = (entry.index + bodies.n - count) % bodies.n;
    }
    return {Bodies(std::move(id), std::move(mass), std::move(pos), std::move(vel)),
            std::move(body_data)};
}

// The GPU sums the pulls of a universe's bodies with a mass directly, without its tree, while
// they are few (BarnesHutCuda::DIRECT_MASSIVE_MAX), however many bodies without one: on each
// other in double precision, as the CPU does, whatever theta, and on those without a mass in
// single precision relative to each separation.
void test_direct(SimType simtype) {
    if (simtype != SimType::BARNES_HUT_GPU) {
        throw std::runtime_error("Only Barnes-Hut GPU sums directly");
    }
    // Ten planets' system among 5,000 particles (moon_system()) with only its star and planets
    // left with a mass, one step of a microsecond from rest against exact sums: its moons, a
    // millionth of the system from their planets, are among the bodies without one
    Bodies particles = moon_system(9, 5000);
    for (uint64_t i = 0; i < particles.n; i++) {
        if (particles.id(i).starts_with("moon") || particles.id(i).starts_with("particle")) {
            particles.mass(i) = 0.0;
        }
    }
    const Config::Simulation step_cfg = sim_config(simtype, 1e-6, 1);
    Bodies kicked = particles;
    simulate(step_cfg, kicked);
    CHECK(all_finite(kicked));
    double massive_error = 0.0, massless_error = 0.0;
    for (uint64_t i = 0; i < particles.n; i++) {
        double& error = particles.mass(i) > 0.0 ? massive_error : massless_error;
        error = std::max(error, force_error(particles, kicked, step_cfg.timestep, 0.0, i));
    }

    // extra_force_system() with its asteroids massless, the star, the planet and its moons left
    // with a mass and put after half of the asteroids, softened by a tenth of the innermost
    // asteroids' distance from the star, and its extra forces: against All Pairs, as in
    // test_agreement(), and its momentum, as in test_reactions()
    constexpr uint64_t MASSIVE = 5, BEFORE = 500;
    const auto [with_asteroids, entries] = extra_force_system();
    const auto [system, body_data] = first_last(without_masses(with_asteroids, MASSIVE), entries,
            with_asteroids.n - BEFORE);
    Config::Simulation cfg = sim_config(simtype, 20.0, 200);
    cfg.softening_length_m = 3e7;
    Bodies reference = system;
    Config::Simulation reference_cfg = cfg;
    reference_cfg.simtype = SimType::ALL_PAIRS;
    simulate(reference_cfg, reference, body_data);
    Bodies bodies = system;
    simulate(cfg, bodies, body_data);
    CHECK(all_finite(bodies));
    const double massive_difference =
            relative_difference(system, reference, bodies, BEFORE, BEFORE + MASSIVE);
    const double difference = relative_difference(system, reference, bodies);
    const auto [before, scale] = momentum(system);
    const double momentum_change = (momentum(bodies).first - before).length() / scale;

    // Paused, as in test_pause(): the bodies with a mass differ from an uninterrupted run's by
    // rounding. Those without one differ by their single precision pulls' noise, which the two
    // runs sample apart from the first rounding that falls the other way (6e-6 to 4e-5 after
    // these 3,000 steps, the innermost asteroids' 67 orbits).
    Config::Simulation long_cfg = cfg;
    long_cfg.iterations = 3000;
    Bodies uninterrupted = system;
    simulate(long_cfg, uninterrupted, body_data);
    Bodies paused = system;
    const uint32_t pauses = simulate_paused(long_cfg, paused, body_data);
    CHECK(all_finite(paused));
    const double massive_pause_difference =
            relative_difference(system, uninterrupted, paused, BEFORE, BEFORE + MASSIVE);
    const double pause_difference = relative_difference(system, uninterrupted, paused);

    // The bodies with a mass pull each other, and note where they are, before any body moves,
    // and they move while most of the others are still to sum their pulls, from where they were:
    // a star moving along at the orbital speed, 300,000 probes on a circular orbit round it and
    // after them a planet too light to disturb them, on orbits that are circular again after two
    // (see test_orbit()). Pulled from where the star has moved to, they would be 2e-2 eccentric.
    constexpr uint32_t PROBES = 300'000;
    constexpr double RADIUS = 1.5e11, PLANET = 1e9;
    constexpr uint64_t STEPS_PER_ORBIT = 300, ORBITS = 2;
    const double speed = std::sqrt(G * SOLAR_MASS / RADIUS);
    const double period = 2 * std::numbers::pi * RADIUS / speed;
    std::vector<std::string> id = {"star"};
    std::vector<double> mass = {SOLAR_MASS};
    std::vector<Vector> pos = {{}}, vel = {{speed, 0.0, 0.0}};
    for (uint32_t k = 0; k <= PROBES; k++) {
        const double phase = 2 * std::numbers::pi * k / (PROBES + 1);
        id.push_back(k < PROBES ? "probe-" + std::to_string(k) : "planet");
        mass.push_back(k < PROBES ? 0.0 : PLANET);
        pos.push_back(RADIUS * Vector(std::cos(phase), std::sin(phase), 0.0));
        vel.push_back(speed * Vector(1.0 - std::sin(phase), std::cos(phase), 0.0));
    }
    Bodies ring(std::move(id), std::move(mass), std::move(pos), std::move(vel));
    simulate(sim_config(simtype, period / STEPS_PER_ORBIT, STEPS_PER_ORBIT * ORBITS), ring);
    double probe_eccentricity = 0.0, planet_eccentricity = 0.0;
    for (uint64_t i = 1; i < ring.n; i++) {
        const Vector r = ring.pos(i) - ring.pos(0);
        const Vector v = ring.vel(i) - ring.vel(0);
        const double e = (v.cross(r.cross(v)) / (G * SOLAR_MASS) - r / r.length()).length();
        double& eccentricity = ring.mass(i) > 0.0 ? planet_eccentricity : probe_eccentricity;
        eccentricity = std::max(eccentricity, e);
    }

    // As many stars as it sums directly, and one more, which go through the tree
    const auto largest_error = [simtype](uint32_t stars) {
        const Bodies initial = plummer_sphere(stars, 10);
        Config::Simulation one_step = sim_config(simtype, 1.0, 1);
        one_step.theta = 0.0;
        one_step.softening_length_m = SOFTENING;
        Bodies stepped = initial;
        simulate(one_step, stepped);
        return force_errors(initial, stepped, one_step.timestep, SOFTENING).back();
    };
    const double most_error = largest_error(BarnesHutCuda::DIRECT_MASSIVE_MAX);
    const double tree_error = largest_error(BarnesHutCuda::DIRECT_MASSIVE_MAX + 1);

    fmt::println("Largest force error of the bodies with a mass: {:.3g}, without: {:.3g}; "
            "difference to All Pairs with extra forces every {} steps: {:.3g}, {:.3g}; momentum "
            "change: {:.3g}; after {} pauses: {:.3g}, {:.3g}; eccentricity of a planet after {} "
            "probes: {:.3g}, of the probes: {:.3g}; {} stars: {:.3g}, one more: {:.3g}",
            massive_error, massless_error, extra_force_interval, massive_difference, difference,
            momentum_change, pauses, massive_pause_difference, pause_difference, PROBES,
            planet_eccentricity, probe_eccentricity, BarnesHutCuda::DIRECT_MASSIVE_MAX,
            most_error, tree_error);
    // Measured: 4e-16 and 5e-7; 5e-15 and 2e-6; 2e-15
    CHECK(massive_error < 1e-12);
    CHECK(massless_error < 1e-5);
    CHECK(massive_difference < 1e-9);
    CHECK(difference < 1e-5);
    CHECK(momentum_change < 1e-13);
    CHECK(pauses >= 10);
    CHECK(massive_pause_difference < 1e-9);
    CHECK(pause_difference < 1e-3);
    CHECK(planet_eccentricity < 1e-5);
    CHECK(probe_eccentricity < 1e-5);
    // 1.5e-14, and 1.6e-6 in the tree's single precision
    CHECK(most_error < 1e-12);
    CHECK(tree_error > 1e-10 && tree_error < 1e-5);
}
#endif

// The extra forces' tests: a relativistic or oblate body's entry of the Bodies section, the only
// one of the universe's (its first body's, at index 0)
std::vector<Config::IndexedBodyData> body_data(Config::BodyData data, uint64_t index = 0) {
    return {{.index = index, .data = std::move(data)}};
}

// The signed angle from `a` to `b` about `axis`
double angle_about(const Vector& a, const Vector& b, const Vector& axis) {
    return std::atan2(a.cross(b).dot(axis) / axis.length(), a.dot(b));
}

// The Laplace-Runge-Lenz vector of an orbit of gravitational parameter mu: towards the
// periapsis, as long as the eccentricity
Vector eccentricity_vector(const Vector& r, const Vector& v, double mu) {
    return v.cross(r.cross(v)) / mu - r / r.length();
}

// A massless probe on an orbit of eccentricity 0.8 around a relativistic black hole of 4 million
// solar masses, 1,000 AU across (S2's around Sagittarius A*), inclined by 30 degrees, at 4,000
// steps an orbit from the apoapsis, both moving along at 3,700 km/s (the 1PN term takes the
// probe's velocity relative to the hole). Against the same Newtonian run, its periapsis precesses
// by 6 pi mu / (c^2 a (1 - e^2)) an orbit (2.1e-3 rad; measured 4e-4 more), and it keeps its 1PN
// energy, v^2/2 - mu/r + (3/8 v^4 + 3/2 mu v^2 / r + 1/2 mu^2 / r^2) / c^2: in 20 orbits it changes
// by 0.11 of its 1PN terms (a drift in proportion to the timestep and to mu / (c^2 a), left by
// synchronizing the velocity by the Newtonian pull alone), while velocities half a step behind the
// positions would change it by 200 times them. Equal masses don't act on each other.
void test_relativity(SimType simtype) {
    constexpr double MASS = 4e6 * SOLAR_MASS, AXIS = 1000.0 * 1.496e11, ECCENTRICITY = 0.8;
    constexpr double INCLINATION = 30.0 * std::numbers::pi / 180.0;  // about the x axis
    constexpr uint64_t STEPS_PER_ORBIT = 4000, ORBITS = 20;
    constexpr double C = Constants::Simulation::SPEED_OF_LIGHT;
    const double mu = G * MASS;
    const double period = 2 * std::numbers::pi * std::sqrt(AXIS * AXIS * AXIS / mu);
    const double apoapsis = AXIS * (1.0 + ECCENTRICITY);
    const double speed = std::sqrt(mu * (1.0 - ECCENTRICITY) / apoapsis);
    const Vector along(2e6, -3e6, 1e6);  // m/s
    const Bodies initial({"hole", "probe"}, {MASS, 0.0}, {{0.0, 0.0, 0.0}, {apoapsis, 0.0, 0.0}},
            {along,
                    along + Vector(0.0, speed * std::cos(INCLINATION),
                                    speed * std::sin(INCLINATION))});
    const Config::Simulation cfg =
            sim_config(simtype, period / STEPS_PER_ORBIT, STEPS_PER_ORBIT * ORBITS);
    Bodies newtonian = initial;
    simulate(cfg, newtonian);
    Bodies relativistic = initial;
    simulate(cfg, relativistic, body_data({.radius_m = std::nullopt, .relativistic = true,
                                        .zonal = {}, .pole = std::nullopt}));

    const auto relative = [](const Bodies& bodies) {
        return std::pair(bodies.pos(1) - bodies.pos(0), bodies.vel(1) - bodies.vel(0));
    };
    const auto energy = [mu](const std::pair<Vector, Vector>& state) {
        const double r = state.first.length(), v_sq = state.second.lengthSquared();
        return 0.5 * v_sq - mu / r
               + (0.375 * v_sq * v_sq + 1.5 * mu * v_sq / r + 0.5 * mu * mu / (r * r)) / (C * C);
    };
    const auto [r, v] = relative(relativistic);
    const auto [r_newton, v_newton] = relative(newtonian);
    const double precession = angle_about(eccentricity_vector(r_newton, v_newton, mu),
            eccentricity_vector(r, v, mu), r.cross(v));
    const double expected = ORBITS * 6 * std::numbers::pi * mu
                            / (C * C * AXIS * (1.0 - ECCENTRICITY * ECCENTRICITY));
    // Relative to the 1PN terms of the energy
    const double energy_change = std::abs(energy({r, v}) - energy(relative(initial)))
                                 / std::abs(energy(relative(initial)) + mu / (2 * AXIS));
    fmt::println("Periapsis precession in {} orbits: {:.6g} rad, expected {:.6g} (ratio {:.6f}); "
            "1PN energy change {:.3g} of its 1PN terms", ORBITS, precession, expected,
            precession / expected, energy_change);
    CHECK(all_finite(relativistic));
    CHECK_NEAR(precession, expected, 0.01 * expected);
    CHECK(energy_change < 0.5);
    // The forces lie in the orbit's plane
    const auto [r_start, v_start] = relative(initial);
    CHECK_NEAR(r.cross(v).normalized().dot(r_start.cross(v_start).normalized()), 1.0, 1e-12);

    // A binary of two relativistic stars of a solar mass is Newtonian, to rounding: the CPU's kicks
    // sum the velocities' changes in another order once there are extra forces (2e-16)
    const Bodies binary({"a", "b"}, {SOLAR_MASS, SOLAR_MASS}, {{-1e9, 0.0, 0.0}, {1e9, 0.0, 0.0}},
            {{0.0, -1e5, 2e4}, {0.0, 1e5, -2e4}});
    const Config::Simulation binary_cfg = sim_config(simtype, 10.0, 1000);
    Bodies binary_newtonian = binary;
    simulate(binary_cfg, binary_newtonian);
    Bodies binary_relativistic = binary;
    const Config::BodyData relativistic_data{.radius_m = 7e8, .relativistic = true, .zonal = {},
            .pole = std::nullopt};
    simulate(binary_cfg, binary_relativistic,
            {{.index = 0, .data = relativistic_data}, {.index = 1, .data = relativistic_data}});
    const double binary_difference =
            relative_difference(binary, binary_newtonian, binary_relativistic);
    fmt::println("A relativistic binary of equal masses against a Newtonian one: {:.3g}",
            binary_difference);
    CHECK(binary_difference < 1e-13);
}

// The zonal harmonics' potential mu sum_n J_n R^n P_n(s) / r^(n+1), with Legendre polynomials from
// the standard library, whose gradient is the opposite of their pull
double zonal_potential(const Vector& r, const ExtraForces::Source& source) {
    const double dist = r.length();
    const double s = r.dot({source.pole.x, source.pole.y, source.pole.z}) / dist;
    double sum = 0.0;
    for (uint32_t n = 2; n <= source.degree; n++) {
        sum += source.zonal[n] * std::pow(source.radius / dist, n) * std::legendre(n, s);
    }
    return source.mu * sum / dist;
}

// The orientation of an orbit in the frame of an oblate body's equator: the inclination, the
// ascending node's longitude from `x_axis` and the argument of periapsis
struct Orientation {
    double inclination, node, periapsis;
};

Orientation orientation(const Vector& r, const Vector& v, double mu, const Vector& pole,
        const Vector& x_axis) {
    const Vector h = r.cross(v);
    const Vector node = pole.cross(h);
    return {std::acos(h.dot(pole) / h.length()), angle_about(x_axis, node, pole),
            angle_about(node, eccentricity_vector(r, v, mu), h)};
}

// An Earth with J2 = 1e-3 about a tilted pole, and a massless probe on an orbit of a = 3 R,
// e = 0.2, inclined by 50 degrees to its equator, at 1000 steps an orbit for 50 orbits from the
// apoapsis. Against the same Newtonian run, its node regresses by -(3/2) n J2 (R/p)^2 cos i and its
// periapsis advances by (3/4) n J2 (R/p)^2 (5 cos^2 i - 1), to first order in J2: 0.036 and 0.030
// rad, which first-order theory gives within 1e-3. The harmonics' pulls are the gradient of their
// potential up to J8, at the poles too; zero coefficients pull nothing, exactly; a body inside the
// radius feels the surface's field, one at the center nothing; and the even harmonics keep an
// equatorial ring exactly in its plane, while an odd one doesn't.
void test_oblateness(SimType simtype) {
    constexpr double MASS = 6e24, RADIUS = 6.4e6, J2 = 1e-3;
    constexpr double AXIS = 3.0 * RADIUS, ECCENTRICITY = 0.2, INCLINATION = 50.0;  // degrees
    constexpr uint64_t STEPS_PER_ORBIT = 1000, ORBITS = 50;
    const double mu = G * MASS;
    const Vector pole = Vector(0.3, -0.2, 1.0).normalized();
    const Vector x_axis = Vector(0.0, 0.0, 1.0).cross(pole).normalized();  // in the equator
    const Vector y_axis = pole.cross(x_axis);
    const Config::BodyData oblate{.radius_m = RADIUS, .relativistic = false, .zonal = {J2},
            .pole = pole};

    // From the apoapsis, with the node 30 degrees from the x axis and the periapsis 40 from it
    const double i = INCLINATION * std::numbers::pi / 180.0;
    const double node = 30.0 * std::numbers::pi / 180.0;
    const double periapsis = 40.0 * std::numbers::pi / 180.0;
    const Vector node_axis = std::cos(node) * x_axis + std::sin(node) * y_axis;
    const Vector normal = std::cos(i) * pole - std::sin(i) * pole.cross(node_axis);
    const Vector towards_periapsis = std::cos(periapsis) * node_axis
                                     + std::sin(periapsis) * normal.cross(node_axis);
    const double apoapsis = AXIS * (1.0 + ECCENTRICITY);
    const double speed = std::sqrt(mu * (1.0 - ECCENTRICITY) / apoapsis);
    const Bodies initial({"earth", "probe"}, {MASS, 0.0}, {{}, -apoapsis * towards_periapsis},
            {{}, -speed * normal.cross(towards_periapsis)});
    const double period = 2 * std::numbers::pi * std::sqrt(AXIS * AXIS * AXIS / mu);
    const Config::Simulation cfg =
            sim_config(simtype, period / STEPS_PER_ORBIT, STEPS_PER_ORBIT * ORBITS);
    Bodies newtonian = initial;
    simulate(cfg, newtonian);
    Bodies bodies = initial;
    simulate(cfg, bodies, body_data(oblate));

    const Orientation start = orientation(initial.pos(1), initial.vel(1), mu, pole, x_axis);
    const Orientation without = orientation(newtonian.pos(1) - newtonian.pos(0),
            newtonian.vel(1) - newtonian.vel(0), mu, pole, x_axis);
    const Orientation end = orientation(bodies.pos(1) - bodies.pos(0),
            bodies.vel(1) - bodies.vel(0), mu, pole, x_axis);
    const double p = AXIS * (1.0 - ECCENTRICITY * ECCENTRICITY);
    const double rate = 2 * std::numbers::pi * ORBITS * J2 * (RADIUS / p) * (RADIUS / p);
    const double expected_node = -1.5 * rate * std::cos(i);
    const double expected_periapsis = 0.75 * rate * (5 * std::cos(i) * std::cos(i) - 1);
    const double node_change = std::remainder(end.node - without.node, 2 * std::numbers::pi);
    const double periapsis_change =
            std::remainder(end.periapsis - without.periapsis, 2 * std::numbers::pi);
    fmt::println("In {} orbits: node {:.6g} rad, expected {:.6g} (ratio {:.6f}); periapsis {:.6g} "
            "rad, expected {:.6g} (ratio {:.6f}); inclination {:.3g} rad", ORBITS, node_change,
            expected_node, node_change / expected_node, periapsis_change, expected_periapsis,
            periapsis_change / expected_periapsis, end.inclination - start.inclination);
    CHECK(all_finite(bodies));
    CHECK_NEAR(node_change, expected_node, 0.01 * std::abs(expected_node));
    CHECK_NEAR(periapsis_change, expected_periapsis, 0.01 * std::abs(expected_periapsis));
    CHECK_NEAR(end.inclination, start.inclination, 1e-3 * i);

    // Up to J8, against the gradient of their potential, outside the radius and at the poles
    ExtraForces::Source source{.index = 0, .mass = MASS, .inv_mass = 1.0 / MASS, .mu = mu,
            .floor_sq = RADIUS * RADIUS, .inv_floor = 1.0 / RADIUS, .relativistic = false,
            .degree = 8, .radius = RADIUS, .pole = {pole.x, pole.y, pole.z},
            .zonal = {0.0, 0.0, 1.1e-3, -2.5e-6, -1.6e-6, -2.3e-7, 5.4e-7, -3.5e-7, 2e-7},
            .tesseral_degree = 0, .prime_meridian = {}, .spin_rate = 0.0, .axis_x = {},
            .axis_y = {}, .tide = 0.0, .time_lag = 0.0, .spin = {}};
    std::mt19937_64 rng(9);
    std::vector<Vector> points = {1.5 * RADIUS * pole, -2.0 * RADIUS * pole};
    for (int k = 0; k < 20; k++) {
        points.push_back(RADIUS * (1.0 + 4.0 * std::uniform_real_distribution(0.0, 1.0)(rng))
                         * isotropic(rng));
    }
    double max_gradient_error = 0.0;
    for (const Vector& point : points) {
        const ExtraForces::Vec a = ExtraForces::zonal<8>({point.x, point.y, point.z}, source);
        Vector gradient;
        const double h = 1e-5 * point.length();
        for (const Vector& axis : {Vector(1.0, 0.0, 0.0), Vector(0.0, 1.0, 0.0),
                     Vector(0.0, 0.0, 1.0)}) {
            gradient += axis
                        * (zonal_potential(point + h * axis, source)
                                  - zonal_potential(point - h * axis, source))
                        / (2 * h);
        }
        max_gradient_error = std::max(max_gradient_error,
                (Vector(a.x, a.y, a.z) + gradient).length() / gradient.length());
    }
    fmt::println("Largest error of the harmonics' pulls against their potential's gradient: {:.3g}",
            max_gradient_error);
    CHECK(max_gradient_error < 1e-7);
    // Terms beyond a source's degree add exact zeros, so it can be summed to its own degree
    source.degree = 2;
    std::fill(source.zonal + 3, std::end(source.zonal), 0.0);
    for (const Vector& point : points) {
        const ExtraForces::Vec a8 = ExtraForces::zonal<8>({point.x, point.y, point.z}, source);
        const ExtraForces::Vec a2 = ExtraForces::zonal<2>({point.x, point.y, point.z}, source);
        CHECK(a8.x == a2.x && a8.y == a2.y && a8.z == a2.z);
    }
    Bodies zero = initial;
    simulate(cfg, zero, body_data({.radius_m = RADIUS, .relativistic = false,
                                .zonal = {0.0, 0.0, 0.0}, .pole = pole}));
    CHECK(zero.pos(1) == newtonian.pos(1) && zero.vel(1) == newtonian.vel(1));

    // Inside the radius, at its center and on its surface in the same direction, one microsecond
    // step from rest, with an odd harmonic too, which pulls along the pole at the equator
    const Vector direction = (Vector(1.0, 2.0, 0.0).normalized() + pole).normalized();
    const Bodies probes({"earth", "center", "inside", "surface"}, {MASS, 0.0, 0.0, 0.0},
            {{}, {}, 0.5 * RADIUS * direction, RADIUS * direction}, std::vector<Vector>(4));
    const Config::Simulation step_cfg = sim_config(simtype, 1e-6, 1);
    Bodies newtonian_probes = probes;
    simulate(step_cfg, newtonian_probes);
    Bodies oblate_probes = probes;
    simulate(step_cfg, oblate_probes, body_data({.radius_m = RADIUS, .relativistic = false,
                                              .zonal = {J2, -2.5e-6, -1.6e-6}, .pole = pole}));
    const auto zonal_acc = [&](uint64_t i) {
        return (oblate_probes.vel(i) - newtonian_probes.vel(i)) / step_cfg.timestep;
    };
    CHECK(all_finite(oblate_probes));
    CHECK(zonal_acc(1) == Vector());
    CHECK((zonal_acc(2) - zonal_acc(3)).length() < 1e-9 * zonal_acc(3).length());
    CHECK(zonal_acc(3).length() > 1e-3 * mu / (RADIUS * RADIUS));

    // A ring in the equatorial plane, its particles moving around in it, with a moon
    const auto ring = [&](const std::vector<double>& zonal) {
        std::uniform_real_distribution<double> uniform(0.0, 1.0);
        std::mt19937_64 ring_rng(10);
        std::vector<std::string> id = {"planet", "moon"};
        std::vector<double> mass = {MASS, 1e-2 * MASS};
        std::vector<Vector> pos = {{}, {8.0 * RADIUS, 0.0, 0.0}};
        std::vector<Vector> vel = {{}, {0.0, std::sqrt(mu / (8.0 * RADIUS)), 0.0}};
        for (int k = 0; k < 200; k++) {
            const double radius = RADIUS * (1.5 + 3.5 * uniform(ring_rng));
            const double phi = 2 * std::numbers::pi * uniform(ring_rng);
            id.push_back("particle-" + std::to_string(k));
            mass.push_back(0.0);
            pos.emplace_back(radius * std::cos(phi), radius * std::sin(phi), 0.0);
            vel.push_back(std::sqrt(mu / radius) * Vector(-std::sin(phi), std::cos(phi), 0.0));
        }
        Bodies bodies(std::move(id), std::move(mass), std::move(pos), std::move(vel));
        simulate(sim_config(simtype, 0.01 * period / STEPS_PER_ORBIT, 1000), bodies,
                body_data({.radius_m = RADIUS, .relativistic = false, .zonal = zonal,
                        .pole = Vector(0.0, 0.0, 1.0)}));
        uint64_t off_plane = 0;
        for (uint64_t k = 0; k < bodies.n; k++) {
            off_plane += bodies.pos(k).z != 0.0 || bodies.vel(k).z != 0.0;
        }
        return off_plane;
    };
    const uint64_t off_plane_even = ring({J2, 0.0, -1.6e-6, 0.0, 5.4e-7});
    const uint64_t off_plane_odd = ring({J2, -2.5e-6});
    fmt::println("Bodies of the ring off its plane: {} with J2, J4 and J6, {} with J2 and J3",
            off_plane_even, off_plane_odd);
    CHECK(off_plane_even == 0);
    CHECK(off_plane_odd > 0);
}

// An extra force far weaker than the bodies' pulls acts in full: the Sun's J2 on a probe on
// Mercury's orbit, 5e-11 of the Sun's pull, kicks it by a few ulps of its velocity a step at 12 s,
// and the fourth-order integrator's middle kicks by under one. Its effect after 4e5 steps (56 days,
// 37 m) doubles with J2: the change from 2 J2 to 4 J2 is twice that from J2 to 2 J2, within 1.7e-4
// (5.7e-4 with the fourth-order integrator). A velocity takes the Newtonian and the extra kicks
// summed: taking them one after the other rounded the extra kicks by up to a tenth, of a sign
// that the orbit's phase sets, which made 0.036 (0.088) here, and the J2's effect 3% (5%) too
// large. On the GPU a massless probe's single precision pulls differ between such runs by more
// (0.1), so its probe has Mercury's mass: among few bodies with a mass it takes the pulls in
// double precision and both kicks summed, as on the CPU, in a quarter of the steps (4 s there:
// 1.2e-4, and 1.0e-2 with the kicks one after the other; All Pairs makes 1.2e-4 of them too).
void test_tiny_kicks(SimType simtype) {
    constexpr double RADIUS = 7e8, J2 = 2.2e-7, AXIS = 5.8e10, ECCENTRICITY = 0.2;
    constexpr double INCLINATION = 7.0 * std::numbers::pi / 180.0;  // about the x axis
    constexpr double MERCURY = 3.3e23;  // kg
    const bool gpu = simtype == SimType::BARNES_HUT_GPU;
    const uint64_t steps = gpu ? 100'000 : 400'000;
    const double mu = G * SOLAR_MASS;
    const double periapsis = AXIS * (1.0 - ECCENTRICITY);
    const double speed = std::sqrt(mu * (1.0 + ECCENTRICITY) / periapsis);
    const Bodies initial({"sun", "probe"}, {SOLAR_MASS, gpu ? MERCURY : 0.0},
            {{}, {periapsis, 0.0, 0.0}},
            {{}, {0.0, speed * std::cos(INCLINATION), speed * std::sin(INCLINATION)}});
    const auto run = [&](double j2) {
        Bodies bodies = initial;
        simulate(sim_config(simtype, 12.0, steps), bodies,
                body_data({.radius_m = RADIUS, .relativistic = false, .zonal = {j2},
                        .pole = Vector(0.0, 0.0, 1.0)}));
        return bodies.pos(1) - bodies.pos(0);
    };
    const Vector once = run(J2), twice = run(2.0 * J2), four = run(4.0 * J2);
    const double nonlinearity =
            ((four - twice) - 2.0 * (twice - once)).length() / (2.0 * (twice - once)).length();
    fmt::println("J2's effect from J2 to 2 J2: {:.3g} m; from 2 J2 to 4 J2, against twice that: "
            "{:.3g}", (twice - once).length(), nonlinearity);
    CHECK(nonlinearity < 3e-3);
}

// The reactions of the extra forces keep the total momentum to rounding (1e-15 to 3e-15 of the
// momenta on the CPU) in extra_force_system(), on two threads at theta = 0. The GPU's single
// precision Newtonian pulls change it by 1.2e-7 there, so it is checked by the extra forces' kicks
// alone too: one step of a microsecond from rest with them and one without differ by those kicks
// only, the step moving no body far enough to change its Newtonian pulls. Their momentum is zero
// to rounding, 2e-12 of their sizes, on every backend (on the GPU, reactions weighed by its single
// precision masses made 6e-9).
void test_reactions(SimType simtype) {
    const auto [initial, body_data] = extra_force_system();
    Config::Simulation cfg = sim_config(simtype, 20.0, 200);
    cfg.theta = 0.0;
    cfg.threads = 2;
    Bodies bodies = initial;
    simulate(cfg, bodies, body_data);
    const auto [before, scale] = momentum(initial);
    const double change = (momentum(bodies).first - before).length() / scale;

    Bodies at_rest = initial;
    for (uint64_t k = 0; k < at_rest.n; k++) {
        at_rest.vel(k) = Vector();
    }
    Config::Simulation step_cfg = cfg;
    step_cfg.timestep = 1e-6;
    step_cfg.iterations = 1;
    Bodies newtonian = at_rest;
    simulate(step_cfg, newtonian);
    Bodies extra = at_rest;
    simulate(step_cfg, extra, body_data);
    Vector kicks;
    double kicks_scale = 0.0;
    for (uint64_t k = 0; k < at_rest.n; k++) {
        const Vector kick = at_rest.mass(k) * (extra.vel(k) - newtonian.vel(k));
        kicks += kick;
        kicks_scale += kick.length();
    }
    const double kicks_change = kicks.length() / kicks_scale;

    // Without the reactions 2e-4 and 1
    const double tolerance = simtype == SimType::BARNES_HUT_GPU ? 1e-6 : 1e-14;
    fmt::println("Momentum change: {:.3g} of the momenta (tolerance {:g}); the extra forces' "
            "kicks' momentum: {:.3g} of their sizes", change, tolerance, kicks_change);
    CHECK(all_finite(bodies));
    CHECK(change < tolerance);
    CHECK(kicks_change < 1e-10);
}

// A massless probe on an orbit of eccentricity 0.5 around a star, 1 AU across, inclined by 30
// degrees, from the periapsis for one orbit, both moving along at 20 km/s: it ends where it
// started, the star's motion apart, and its distance from there is the integrator's error. The
// fourth-order integrator's falls 16-fold when the timestep halves (from 3.3e-4 of the axis at 200
// steps an orbit to 2.1e-5 at 400; 15.5-fold on the GPU, whose single precision forces add their
// errors), the leapfrog's 4-fold. Both are symmetric compositions, so that running back with the
// velocities reversed returns to the start to rounding (1e-14 on every backend).
void test_integrator(SimType simtype) {
    constexpr double AXIS = 1.496e11, ECCENTRICITY = 0.5;
    constexpr double INCLINATION = 30.0 * std::numbers::pi / 180.0;  // about the x axis
    const double mu = G * SOLAR_MASS;
    const double period = 2 * std::numbers::pi * std::sqrt(AXIS * AXIS * AXIS / mu);
    const double periapsis = AXIS * (1.0 - ECCENTRICITY);
    const double speed = std::sqrt(mu * (1.0 + ECCENTRICITY) / periapsis);
    const Vector along(2e4, -1e4, 5e3);  // m/s
    const Bodies initial({"star", "probe"}, {SOLAR_MASS, 0.0},
            {{0.0, 0.0, 0.0}, {periapsis, 0.0, 0.0}},
            {along,
                    along + Vector(0.0, speed * std::cos(INCLINATION),
                                    speed * std::sin(INCLINATION))});
    const auto error = [&](bool fourth, uint64_t steps) {
        Config::Simulation cfg = sim_config(simtype, period / steps, steps);
        cfg.realism.fourth_order = fourth;
        Bodies bodies = initial;
        simulate(cfg, bodies);
        return (bodies.pos(1) - initial.pos(1) - along * period).length() / AXIS;
    };
    const double fourth_ratio = error(true, 200) / error(true, 400);
    const double leapfrog_ratio = error(false, 200) / error(false, 400);

    // There and back, with the velocities reversed
    Config::Simulation cfg = sim_config(simtype, period / 200, 150);
    cfg.realism.fourth_order = true;
    Bodies bodies = initial;
    const auto reverse = [](Bodies& b) {
        for (uint64_t i = 0; i < b.n; i++) {
            b.vel(i) = -b.vel(i);
        }
    };
    simulate(cfg, bodies);
    const Bodies there = bodies;
    reverse(bodies);
    simulate(cfg, bodies);
    reverse(bodies);
    const double back = relative_difference(there, initial, bodies);
    fmt::println("Error ratio between 200 and 400 steps an orbit: {:.3f} (fourth order), {:.3f} "
            "(leapfrog); back after 150 steps there: {:.3g}", fourth_ratio, leapfrog_ratio, back);
    CHECK(all_finite(bodies));
    CHECK_NEAR(fourth_ratio, 16.0, 1.0);
    CHECK_NEAR(leapfrog_ratio, 4.0, 0.25);
    CHECK(back < 1e-10);
}

// The energy, momentum and angular momentum of bodies that pull each other relativistically, to
// first order in 1/c^2: those of the Einstein-Infeld-Hoffmann Lagrangian (Landau & Lifshitz,
// 106.17), which its equations conserve, as Newtonian and 1PN parts
struct Conserved {
    double energy, energy_1pn;
    Vector momentum, momentum_1pn, angular, angular_1pn;
};

Conserved conserved(const Bodies& b) {
    constexpr double C_SQ = Constants::Simulation::SPEED_OF_LIGHT
                            * Constants::Simulation::SPEED_OF_LIGHT;
    Conserved q{};
    for (uint64_t i = 0; i < b.n; i++) {
        const Vector& v = b.vel(i);
        const double m = b.mass(i), v_sq = v.lengthSquared();
        q.energy += 0.5 * m * v_sq;
        q.energy_1pn += 0.375 * m * v_sq * v_sq / C_SQ;
        q.momentum += m * v;
        q.angular += m * b.pos(i).cross(v);
        double phi = 0.0;  // the others' potential
        Vector p = 0.5 * m * v_sq * v;  // the 1PN part of dL/dv, times c^2
        for (uint64_t j = 0; j < b.n; j++) {
            if (j == i) {
                continue;
            }
            const Vector d = b.pos(i) - b.pos(j);
            const double r = d.length();
            const Vector n = d / r;
            const double k = G * m * b.mass(j) / r;
            phi += G * b.mass(j) / r;
            q.energy -= 0.5 * k;
            const Vector& u = b.vel(j);
            q.energy_1pn += (1.5 * k * v_sq - 0.25 * k * (7.0 * v.dot(u) + v.dot(n) * u.dot(n)))
                            / C_SQ;
            p += 3.0 * k * v - 0.5 * k * (7.0 * u + u.dot(n) * n);
        }
        q.energy_1pn += 0.5 * m * phi * phi / C_SQ;
        q.momentum_1pn += p / C_SQ;
        q.angular_1pn += b.pos(i).cross(p) / C_SQ;
    }
    return q;
}

// Relativity between all pairs (All Pairs only): the EIH equations, which need no relativistic
// bodies. A massless probe around a black hole at rest feels exactly the test-particle term, bit
// for bit, and test_relativity()'s probe on an S2-like orbit around a moving hole precesses as
// much, within 1.1e-4 (1.0e-4 every 16 steps). Unlike that term, they make two black holes of
// equal masses, on an orbit of e = 0.5 and 1e9 m across, precess by 6 pi G (m_1 + m_2) / (c^2 a
// (1 - e^2)) an orbit (3.6e-4 rad; measured 0.66% more in 20 orbits, from where the last one ends:
// the osculating orbit swings by about G m / (c^2 a)), and in a hierarchical triple of black holes,
// with the fourth-order integrator every step, they keep the 1PN energy, momentum and angular
// momentum to 1.1e-4, 3.1e-4 and 1.3e-4 of what the Newtonian ones change by (any of their
// coefficients changed makes 0.04 to 1 in one of them, velocities synchronized the wrong way round
// 0.14-0.38). They replace the test-particle term, so a relativistic entry changes nothing, and the
// trees refuse them.
void test_all_pairs_relativity(SimType simtype) {
    constexpr double C = Constants::Simulation::SPEED_OF_LIGHT;
    const auto with_eih = [](Config::Simulation cfg) {
        cfg.realism.all_pairs_relativity = true;
        return cfg;
    };
    const Config::BodyData relativistic{.radius_m = std::nullopt, .relativistic = true,
            .zonal = {}, .pole = std::nullopt};
    // The relative orbit's eccentricity vector, of the gravitational parameter of both bodies
    const auto eccentricity = [](const Bodies& b, uint64_t i, uint64_t j) {
        return eccentricity_vector(b.pos(i) - b.pos(j), b.vel(i) - b.vel(j),
                G * (b.mass(i) + b.mass(j)));
    };

    // A probe 100 gravitational radii from a hole at rest, moving at a tenth of c: one second's
    // step, which moves it by 5e-5 of its distance, the same in every run
    constexpr double HOLE = 4e6 * SOLAR_MASS;
    const double r_g = G * HOLE / (C * C);
    const Bodies probe({"hole", "probe"}, {HOLE, 0.0}, {{}, {80 * r_g, -50 * r_g, 30 * r_g}},
            {{}, {0.03 * C, 0.08 * C, -0.04 * C}});
    const Config::Simulation step_cfg = sim_config(simtype, 1.0, 1);
    Bodies newtonian = probe, test_particle = probe, all_pairs = probe;
    simulate(step_cfg, newtonian);
    simulate(step_cfg, test_particle, body_data(relativistic));
    simulate(with_eih(step_cfg), all_pairs);
    const Vector term = test_particle.vel(1) - newtonian.vel(1);
    const double agreement = (all_pairs.vel(1) - test_particle.vel(1)).length() / term.length();
    CHECK(all_pairs.vel(0) == newtonian.vel(0));

    // test_relativity()'s probe, at the interval of the test
    constexpr double AXIS = 1000.0 * 1.496e11, ECCENTRICITY = 0.8;
    constexpr uint64_t STEPS_PER_ORBIT = 4000, ORBITS = 20;
    const double mu = G * HOLE;
    const double period = 2 * std::numbers::pi * std::sqrt(AXIS * AXIS * AXIS / mu);
    const double apoapsis = AXIS * (1.0 + ECCENTRICITY);
    const double speed = std::sqrt(mu * (1.0 - ECCENTRICITY) / apoapsis);
    const Vector along(2e6, -3e6, 1e6);  // m/s
    const Bodies s2({"hole", "probe"}, {HOLE, 0.0}, {{0.0, 0.0, 0.0}, {apoapsis, 0.0, 0.0}},
            {along, along + Vector(0.0, 0.5 * speed, 0.5 * std::sqrt(3.0) * speed)});
    const Config::Simulation cfg =
            sim_config(simtype, period / STEPS_PER_ORBIT, STEPS_PER_ORBIT * ORBITS);
    Bodies s2_newtonian = s2, s2_eih = s2;
    simulate(cfg, s2_newtonian);
    simulate(with_eih(cfg), s2_eih);
    const Vector s2_normal = (s2_eih.pos(1) - s2_eih.pos(0)).cross(s2_eih.vel(1) - s2_eih.vel(0));
    const double s2_ratio =
            angle_about(eccentricity(s2_newtonian, 1, 0), eccentricity(s2_eih, 1, 0), s2_normal)
            / (ORBITS * 6 * std::numbers::pi * mu
                    / (C * C * AXIS * (1.0 - ECCENTRICITY * ECCENTRICITY)));

    // Two black holes of 10 solar masses
    constexpr double BINARY_AXIS = 1e9, BINARY_E = 0.5;
    const double mu_binary = G * 20 * SOLAR_MASS;
    const double binary_period =
            2 * std::numbers::pi * std::sqrt(BINARY_AXIS * BINARY_AXIS * BINARY_AXIS / mu_binary);
    const double binary_speed = std::sqrt(mu_binary * (1.0 + BINARY_E) / (BINARY_AXIS
                                                                        * (1.0 - BINARY_E)));
    const double half = 0.5 * BINARY_AXIS * (1.0 - BINARY_E);
    const Bodies binary({"a", "b"}, {10 * SOLAR_MASS, 10 * SOLAR_MASS},
            {{-half, 0.0, 0.0}, {half, 0.0, 0.0}},
            {{0.0, -0.5 * binary_speed, 0.0}, {0.0, 0.5 * binary_speed, 0.0}});
    const Config::Simulation binary_cfg = sim_config(simtype, binary_period / STEPS_PER_ORBIT,
            STEPS_PER_ORBIT * ORBITS);
    Bodies binary_newtonian = binary, binary_eih = binary, binary_test_particle = binary;
    simulate(binary_cfg, binary_newtonian);
    simulate(with_eih(binary_cfg), binary_eih);
    simulate(binary_cfg, binary_test_particle,
            {{.index = 0, .data = relativistic}, {.index = 1, .data = relativistic}});
    const double binary_ratio =
            angle_about(eccentricity(binary_newtonian, 1, 0), eccentricity(binary_eih, 1, 0),
                    {0.0, 0.0, 1.0})
            / (ORBITS * 6 * std::numbers::pi * mu_binary
                    / (C * C * BINARY_AXIS * (1.0 - BINARY_E * BINARY_E)));
    // Newtonian to rounding, which 20 eccentric orbits make 3.7e-9 (see test_relativity())
    CHECK(relative_difference(binary, binary_newtonian, binary_test_particle) < 1e-7);
    // A triple: the binary, and a black hole of 5 solar masses 1.5e10 m from it, inclined, at 4,000
    // steps an orbit of the binary for 2.5 of them, from its periapsis to an apoapsis, where the
    // Newtonian quantities differ most from the start
    const Vector third_at(0.0, 1.5e10, 2e9);
    const double third_speed = std::sqrt(G * 25 * SOLAR_MASS / third_at.length());
    std::vector<Vector> pos = {binary.pos(0), binary.pos(1), third_at};
    std::vector<Vector> vel = {binary.vel(0), binary.vel(1), {-third_speed, 0.0, 0.0}};
    const std::vector<double> mass = {10 * SOLAR_MASS, 10 * SOLAR_MASS, 5 * SOLAR_MASS};
    Vector com_vel;  // at rest, as a whole
    for (int k = 0; k < 3; k++) {
        com_vel += mass[k] / (25 * SOLAR_MASS) * vel[k];
    }
    for (Vector& v : vel) {
        v -= com_vel;
    }
    const Bodies triple({"a", "b", "c"}, std::vector<double>(mass), std::move(pos),
            std::move(vel));
    Bodies triple_eih = triple;
    Config::Simulation triple_cfg = with_eih(sim_config(simtype, binary_period / 1000, 2500));
    triple_cfg.realism.fourth_order = true;
    triple_cfg.realism.extra_force_interval = 1;  // every 16 steps, 62 blocks an orbit: 6e-2
    simulate(triple_cfg, triple_eih);
    const Conserved start = conserved(triple), end = conserved(triple_eih);
    // The 1PN quantities' changes, relative to those of the Newtonian ones
    const double energy = std::abs(end.energy + end.energy_1pn - start.energy - start.energy_1pn)
                          / std::abs(end.energy - start.energy);
    const double momentum = (end.momentum + end.momentum_1pn - start.momentum - start.momentum_1pn)
                                    .length()
                            / (end.momentum - start.momentum).length();
    const double angular = (end.angular + end.angular_1pn - start.angular - start.angular_1pn)
                                   .length()
                           / (end.angular - start.angular).length();

    // A relativistic entry changes nothing, oblateness still acts, and the trees refuse it
    const auto [system, system_data] = extra_force_system();
    Config::Simulation system_cfg = with_eih(sim_config(simtype, 20.0, 50));
    Bodies with_entry = system, without_entry = system;
    simulate(system_cfg, with_entry, system_data);
    simulate(system_cfg, without_entry, {system_data[1]});
    Bodies without_oblateness = system;
    simulate(system_cfg, without_oblateness, {});
    CHECK(with_entry.pos(5) == without_entry.pos(5) && with_entry.vel(5) == without_entry.vel(5));
    CHECK(with_entry.pos(2) != without_oblateness.pos(2));
    for (const SimType tree : {SimType::BARNES_HUT, SimType::BARNES_HUT_GPU}) {
        system_cfg.simtype = tree;
        Bodies bodies = system;
        CHECK_THROWS(create_sim(system_cfg, bodies, {}));
    }

    fmt::println("Against the test-particle term at rest: {:.3g}; precession over theory: {:.6f} "
            "(S2-like, every {} steps), {:.6f} (binary of equal masses); the triple's 1PN energy, "
            "momentum and angular momentum change by {:.3g}, {:.3g}, {:.3g} of the Newtonian ones'",
            agreement, s2_ratio, extra_force_interval, binary_ratio, energy, momentum, angular);
    CHECK(all_finite(s2_eih) && all_finite(binary_eih) && all_finite(triple_eih));
    CHECK(agreement < 1e-9);
    CHECK_NEAR(s2_ratio, 1.0, 0.01);
    CHECK_NEAR(binary_ratio, 1.0, 0.01);
    CHECK(energy < 0.005);
    CHECK(momentum < 0.005);
    CHECK(angular < 0.005);
}

// A vector of the formulas' type as a Vector
Vector vector(const ExtraForces::Vec& v) {
    return {v.x, v.y, v.z};
}

// A source of `mass` and `radius` with a pole and, turning about it at `spin_rate`, a prime
// meridian, oriented at `time`, the rest of its fields 0
ExtraForces::Source oriented_source(double mass, double radius, const Vector& pole,
        const Vector& prime_meridian, double spin_rate, uint32_t tesseral_degree, double time) {
    ExtraForces::Source source{.index = 0, .mass = mass, .inv_mass = 1.0 / mass, .mu = G * mass,
            .floor_sq = radius * radius, .inv_floor = 1.0 / radius, .relativistic = false,
            .degree = 0, .radius = radius, .pole = {pole.x, pole.y, pole.z}, .zonal = {},
            .tesseral_degree = tesseral_degree,
            .prime_meridian = {prime_meridian.x, prime_meridian.y, prime_meridian.z},
            .spin_rate = spin_rate, .axis_x = {}, .axis_y = {}, .tide = 0.0, .time_lag = 0.0,
            .spin = {}};
    ExtraForces::orient(source, time);
    return source;
}

// The tesseral harmonics' potential energy of a body at r, per unit mass,
//     -mu / r sum_n sum_(m >= 1) (R / r)^n P_nm(sin phi) (C_nm cos(m lambda) + S_nm sin(m lambda))
// in the source's frame, with the standard library's associated Legendre functions (without the
// Condon-Shortley phase, as gravity models have them): its gradient is the opposite of their pull
double tesseral_potential(const Vector& r, const ExtraForces::Source& source,
        const ExtraForces::Tesseral& harmonics) {
    const double dist = r.length();
    const double longitude = std::atan2(r.dot(vector(source.axis_y)), r.dot(vector(source.axis_x)));
    const double sin_latitude = r.dot(vector(source.pole)) / dist;
    double sum = 0.0;
    for (uint32_t n = 2; n <= source.tesseral_degree; n++) {
        for (uint32_t m = 1; m <= n; m++) {
            const uint32_t k = ExtraForces::tesseral_index(n, m);
            sum += std::pow(source.radius / dist, n) * std::assoc_legendre(n, m, sin_latitude)
                   * (harmonics.c[k] * std::cos(m * longitude)
                           + harmonics.s[k] * std::sin(m * longitude));
        }
    }
    return -source.mu * sum / dist;
}

// Random tesseral harmonics up to `degree`, as large as a planet's: normalized ones up to 3e-5,
// made unnormalized by sqrt(2 (2n + 1) (n - m)! / (n + m)!), which P_nm's size makes up for
std::vector<std::vector<std::array<double, 2>>> random_tesseral(uint32_t degree, uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::uniform_real_distribution<double> uniform(-3e-5, 3e-5);
    std::vector<std::vector<std::array<double, 2>>> tesseral;
    for (uint32_t n = 2; n <= degree; n++) {
        std::vector<std::array<double, 2>>& orders = tesseral.emplace_back();
        for (uint32_t m = 1; m <= n; m++) {
            const double norm = std::sqrt(2.0 * (2 * n + 1) * std::tgamma(n - m + 1.0)
                                          / std::tgamma(n + m + 1.0));
            orders.push_back({norm * uniform(rng), norm * uniform(rng)});
        }
    }
    return tesseral;
}

// The tesseral harmonics (CPU algorithms only), in a frame that turns with their body. Up to the
// 8th degree they pull bodies by the opposite of their potential's gradient, near the poles too
// (1.3e-8 of the pull, tolerance 1e-7), and at the poles as near them; inside the radius the
// surface's field, at the center nothing; and their frame turns about the pole by the spin rate
// times the time, a quarter turn taking the prime meridian to the pole times it. A massless probe
// on an orbit of a = 2.5 R, e 0.1, 25 degrees from the equator of a Mars with J2 and harmonics to
// the 4th degree, which turns at 0.31 times the probe's mean motion, exchanges energy and angular
// momentum with the field (its energy changes by twice the harmonics' potential in 30 orbits), but
// keeps its Jacobi integral E - spin . L in the turning field: at 2,000 steps an orbit, within 5e-5
// of their potential (5e-4 every 16 steps), which a frame turning the wrong way, or at half the
// rate, breaks. After the run its prime meridian is the frame's then, at the steps' time (summed
// step by step, the time of 60,000 steps that aren't whole seconds turned it 8e-11 rad wrong). The
// GPU refuses them.
void test_tesseral(SimType simtype) {
    constexpr double MASS = 6.4e23, RADIUS = 3.4e6, J2 = 2e-3;
    constexpr uint32_t DEGREE = 8;
    const Vector pole = Vector(0.2, -0.3, 1.0).normalized();
    const Vector meridian = Vector(1.0, 0.5, 0.0) - Vector(1.0, 0.5, 0.0).dot(pole) * pole;
    const Vector x_axis = meridian.normalized(), y_axis = pole.cross(x_axis);
    const auto tesseral = random_tesseral(DEGREE, 4);
    ExtraForces::Tesseral harmonics{};
    for (uint32_t n = 2; n <= DEGREE; n++) {
        for (uint32_t m = 1; m <= n; m++) {
            harmonics.c[ExtraForces::tesseral_index(n, m)] = tesseral[n - 2][m - 1][0];
            harmonics.s[ExtraForces::tesseral_index(n, m)] = tesseral[n - 2][m - 1][1];
        }
    }

    // Against the gradient of their potential, at a time when the frame has turned
    const ExtraForces::Source source =
            oriented_source(MASS, RADIUS, pole, x_axis, 7e-5, DEGREE, 12345.6);
    std::mt19937_64 rng(17);
    // Near the poles, where only the first order pulls
    std::vector<Vector> points = {1.5 * RADIUS * (pole + 1e-3 * x_axis),
            -2.0 * RADIUS * (pole - 1e-3 * y_axis)};
    for (int k = 0; k < 20; k++) {
        points.push_back(RADIUS * (1.0 + 4.0 * std::uniform_real_distribution(0.0, 1.0)(rng))
                         * isotropic(rng));
    }
    double max_error = 0.0;
    for (const Vector& r : points) {
        const Vector a = vector(ExtraForces::tesseral<DEGREE>({r.x, r.y, r.z}, source, harmonics));
        const double h = 1e-5 * r.length();
        Vector gradient;
        for (int axis = 0; axis < 3; axis++) {
            Vector step;
            (axis == 0 ? step.x : axis == 1 ? step.y : step.z) = h;
            (axis == 0 ? gradient.x : axis == 1 ? gradient.y : gradient.z) =
                    (tesseral_potential(r + step, source, harmonics)
                            - tesseral_potential(r - step, source, harmonics)) / (2.0 * h);
        }
        max_error = std::max(max_error, (a + gradient).length() / a.length());
    }
    // Inside the radius the surface's field, at the center nothing
    const Vector inside = 0.3 * RADIUS * Vector(0.6, -0.48, 0.64);
    const Vector at_surface = inside * (RADIUS / inside.length());
    const auto pull = [&](const Vector& r) {
        return vector(ExtraForces::tesseral<DEGREE>({r.x, r.y, r.z}, source, harmonics));
    };
    CHECK((pull(inside) - pull(at_surface)).length() < 1e-14 * pull(at_surface).length());
    CHECK(pull({}) == Vector());
    // At the poles, as near them
    for (const double side : {1.5, -2.0}) {
        const Vector at_pole = side * RADIUS * pole;
        const Vector near_pole = at_pole + 1e-9 * RADIUS * x_axis;
        CHECK((pull(at_pole) - pull(near_pole)).length() < 1e-8 * pull(at_pole).length());
    }
    // The frame: right-handed and orthonormal, turned a quarter turn in a quarter of a period
    const ExtraForces::Source quarter = oriented_source(MASS, RADIUS, pole, x_axis, 7e-5, DEGREE,
            0.25 * 2.0 * std::numbers::pi / 7e-5);
    CHECK((vector(quarter.axis_x) - y_axis).length() < 1e-12);
    CHECK((vector(quarter.axis_y) + x_axis).length() < 1e-12);
    CHECK(std::abs(vector(source.axis_x).cross(vector(source.axis_y)).dot(pole) - 1.0) < 1e-15);

    // The Jacobi integral of a probe in the turning field
    constexpr double AXIS = 2.5 * RADIUS, ECCENTRICITY = 0.1;
    constexpr uint64_t STEPS_PER_ORBIT = 2000, ORBITS = 30;
    const double mu = G * MASS;
    const double mean_motion = std::sqrt(mu / (AXIS * AXIS * AXIS));
    const double spin_rate = 0.31 * mean_motion;  // not whole turns in the run
    const double period = 2.0 * std::numbers::pi / mean_motion;
    const double apoapsis = AXIS * (1.0 + ECCENTRICITY);
    const double tilt = 25.0 * std::numbers::pi / 180.0;
    const Vector speed = std::sqrt(mu * (1.0 - ECCENTRICITY) / apoapsis)
                         * (std::cos(tilt) * y_axis + std::sin(tilt) * pole);
    const Bodies initial({"mars", "probe"}, {MASS, 0.0}, {{}, apoapsis * x_axis}, {{}, speed});
    const Config::BodyData mars{.radius_m = RADIUS, .zonal = {J2},
            .tesseral = random_tesseral(4, 5), .pole = pole, .prime_meridian = x_axis,
            .spin_rate_rad_s = spin_rate};
    ExtraForces::Tesseral mars_harmonics{};
    for (uint32_t n = 2; n <= 4; n++) {
        for (uint32_t m = 1; m <= n; m++) {
            mars_harmonics.c[ExtraForces::tesseral_index(n, m)] = mars.tesseral[n - 2][m - 1][0];
            mars_harmonics.s[ExtraForces::tesseral_index(n, m)] = mars.tesseral[n - 2][m - 1][1];
        }
    }
    const Config::Simulation cfg =
            sim_config(simtype, period / STEPS_PER_ORBIT, STEPS_PER_ORBIT * ORBITS);
    Bodies probe = initial;
    if (simtype == SimType::BARNES_HUT_GPU) {
        CHECK_THROWS(create_sim(cfg, probe, body_data(mars)));
        return;
    }
    const std::unique_ptr<Simulation> sim = create_sim(cfg, probe, body_data(mars));
    sim->run();
    while (!sim->is_finished()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    sim->pause();
    // Its energy in the field at a time, and its Jacobi integral
    const auto energy = [&](const Bodies& bodies, double time) {
        const Vector r = bodies.pos(1) - bodies.pos(0), v = bodies.vel(1) - bodies.vel(0);
        ExtraForces::Source oblate = oriented_source(MASS, RADIUS, pole, x_axis, spin_rate, 4,
                time);
        oblate.degree = 2;
        oblate.zonal[2] = J2;
        return 0.5 * v.lengthSquared() - mu / r.length() + zonal_potential(r, oblate)
               + tesseral_potential(r, oblate, mars_harmonics);
    };
    const auto jacobi = [&](const Bodies& bodies, double time) {
        const Vector r = bodies.pos(1) - bodies.pos(0), v = bodies.vel(1) - bodies.vel(0);
        return energy(bodies, time) - spin_rate * pole.dot(r.cross(v));
    };
    const double end = cfg.timestep * static_cast<double>(cfg.iterations);
    const double energy_change = std::abs(energy(probe, end) - energy(initial, 0.0));
    // The prime meridian of the frame as it is at the end, for a run that continues from there
    const Vector meridian_now = *sim->body_data_now(body_data(mars))[0].data.prime_meridian;
    const Vector meridian_end = vector(
            oriented_source(MASS, RADIUS, pole, x_axis, spin_rate, 4, end).axis_x);
    const double jacobi_change = std::abs(jacobi(probe, end) - jacobi(initial, 0.0));
    // How much the energy swings: the tesseral potential's size
    const double swing = mu / AXIS * 3e-5 * std::pow(RADIUS / AXIS, 2);
    fmt::println("Tesseral harmonics against their potential's gradient: {:.3g}; a probe's "
            "energy changes by {:.3g} of their potential, its Jacobi integral by {:.3g}; the "
            "prime meridian {:.3g} from the frame's", max_error, energy_change / swing,
            jacobi_change / swing, (meridian_now - meridian_end).length());
    CHECK(all_finite(probe));
    CHECK(max_error < 1e-7);
    CHECK(energy_change > swing);
    CHECK(jacobi_change < 1e-3 * swing);
    // The frame turned for the steps' time (the drifts' sum made 8e-11)
    CHECK((meridian_now - meridian_end).length() < 1e-13);
}

// The force of the tide that a body of mass m at r, moving at v relative to a source of mass
// `mass`, spinning at `spin`, raises on it: as a quadrupole raised by the body's position `lag`
// before in the source's frame, s = r + lag (spin x r - v), the exact gradient of its potential
// -k2 G m R^5 / (2 |s|^5 |x|^5) (3 (x.s)^2 - |x|^2 |s|^2) at x = r, times -m
Vector delayed_tide(const Vector& r, const Vector& v, const Vector& spin, double m, double k2,
        double radius, double lag) {
    const Vector s = r + lag * (spin.cross(r) - v);
    const double xs = r.dot(s), ss = s.dot(s), xx = r.dot(r);
    const Vector gradient = (6.0 * xs * s - 2.0 * ss * r) / std::pow(xx, 2.5)
                            - 5.0 * (3.0 * xs * xs - xx * ss) * r / std::pow(xx, 3.5);
    return m * k2 * G * m * std::pow(radius, 5) / (2.0 * std::pow(ss, 2.5)) * gradient;
}

// The tides (CPU algorithms only), in the constant time lag model. To first order in the lag the
// pull is the force of the quadrupole that the body's position raised a lag before, from the
// spinning source's frame (within 2e-6 of the lag's term, its second order), and velocities lagging
// the positions are brought to their time by the pair's pull. A moon of a tenth of its planet's
// mass on a circular orbit in the planet's equator, 4 radii out, k2 = 1, its tide lagging by 0.03
// rad, moves out by 6 k2 lag (m / M) (R / a)^5 n a (spin - n) if the planet spins 3 times as fast
// as it goes round, and in if a third as fast (1.0012 and 1.0015 of that in 20 orbits). With
// precessing poles the planet's spin, of a small moment of inertia, takes the tide's torque: it
// slows by 2.6%, the moon moves out at the rate of its mean spin (1.0010), and the orbital angular
// momenta and the spin add up to the same, to 1e-11 of what changed. The GPU refuses them.
void test_tides(SimType simtype) {
    // The pull, against the delayed quadrupole's force
    std::mt19937_64 rng(23);
    constexpr double K2 = 0.3, RADIUS = 6.4e6, BODY = 7e22;
    const Vector spin(1e-5, -2e-5, 7e-5);
    ExtraForces::Source earth = oriented_source(6e24, RADIUS, spin.normalized(),
            Vector(1.0, 0.0, 0.0), spin.length(), 0, 0.0);
    earth.tide = 3.0 * K2 * G * std::pow(RADIUS, 5);
    earth.spin = {spin.x, spin.y, spin.z};
    double static_error = 0.0, lag_error = 0.0, sync_error = 0.0;
    for (int k = 0; k < 10; k++) {
        const Vector r = 3e8 * isotropic(rng), v = 1e3 * isotropic(rng);
        const double lag = 0.01;  // a displacement of 7e-7 of the distance
        earth.time_lag = lag;
        const Vector a = vector(ExtraForces::tide({r.x, r.y, r.z}, {v.x, v.y, v.z}, BODY, earth,
                0.0));
        earth.time_lag = 0.0;
        const Vector a_static = vector(ExtraForces::tide({r.x, r.y, r.z}, {v.x, v.y, v.z}, BODY,
                earth, 0.0));
        const Vector f_static = delayed_tide(r, v, spin, BODY, K2, RADIUS, 0.0);
        const Vector f_lagged = delayed_tide(r, v, spin, BODY, K2, RADIUS, lag);
        static_error = std::max(static_error, (BODY * a_static - f_static).length()
                                                      / f_static.length());
        // Velocities `lag` behind the positions are brought to their time by the pair's pull
        earth.time_lag = lag;
        const double velocity_lag = 30.0;
        const Vector lagged = v + velocity_lag * G * (6e24 + BODY) / std::pow(r.length(), 3) * r;
        const Vector synchronized = vector(ExtraForces::tide({r.x, r.y, r.z},
                {lagged.x, lagged.y, lagged.z}, BODY, earth, velocity_lag));
        sync_error = std::max(sync_error, (synchronized - a).length() / (a - a_static).length());
        lag_error = std::max(lag_error, (BODY * (a - a_static) - (f_lagged - f_static)).length()
                                                / (f_lagged - f_static).length());
    }

    // A moon's orbit, out or in
    constexpr double PLANET = 6e24, MOON = 6e23, AXIS = 4.0 * RADIUS, LAG_ANGLE = 0.03;
    const double mu = G * (PLANET + MOON);
    const double mean_motion = std::sqrt(mu / (AXIS * AXIS * AXIS));
    const double period = 2.0 * std::numbers::pi / mean_motion;
    const double ratio = 3.0 * MOON / PLANET * std::pow(RADIUS / AXIS, 5);  // static, over gravity
    const double circular = std::sqrt(mu * (1.0 + ratio) / AXIS);
    const Bodies initial({"planet", "moon"}, {PLANET, MOON},
            {{}, {AXIS, 0.0, 0.0}}, {{0.0, -MOON / (PLANET + MOON) * circular, 0.0},
                                            {0.0, PLANET / (PLANET + MOON) * circular, 0.0}});
    const auto planet = [&](double spin_rate, std::optional<double> moment) {
        return body_data({.radius_m = RADIUS, .pole = Vector(0.0, 0.0, 1.0),
                .spin_rate_rad_s = spin_rate, .moment_of_inertia = moment, .love_number = 1.0,
                .time_lag_s = LAG_ANGLE / (3.0 * mean_motion - mean_motion)});
    };
    const auto semi_major_axis = [&](const Bodies& bodies) {
        const Vector r = bodies.pos(1) - bodies.pos(0), v = bodies.vel(1) - bodies.vel(0);
        const double dist = r.length();
        const double mu_static = mu * (1.0 + ratio * std::pow(AXIS / dist, 5));
        return 1.0 / (2.0 / dist - v.lengthSquared() / mu_static);
    };
    constexpr uint64_t STEPS_PER_ORBIT = 1000, ORBITS = 20;
    const Config::Simulation cfg =
            sim_config(simtype, period / STEPS_PER_ORBIT, STEPS_PER_ORBIT * ORBITS);
    if (simtype == SimType::BARNES_HUT_GPU) {
        Bodies bodies = initial;
        CHECK_THROWS(create_sim(cfg, bodies, planet(3.0 * mean_motion, std::nullopt)));
        return;
    }
    double drift_ratio[3];
    for (const int k : {0, 1}) {
        const double spin_rate = (k == 0 ? 3.0 : 1.0 / 3.0) * mean_motion;
        Bodies bodies = initial;
        const auto data = planet(spin_rate, std::nullopt);
        simulate(cfg, bodies, data);
        const double start = semi_major_axis(initial), end = semi_major_axis(bodies);
        const double axis = 0.5 * (start + end);
        const double n = std::sqrt(mu / (axis * axis * axis));
        const double rate = 6.0 * *data[0].data.time_lag_s * MOON / PLANET
                            * std::pow(RADIUS / axis, 5) * n * axis * (spin_rate - n);
        drift_ratio[k] = (end - start) / (rate * period * ORBITS);
    }

    // The planet's spin takes the tide's torque: with a small moment of inertia it slows by 3% in
    // the run, and the moon moves out at the rate of its mean spin
    constexpr double SMALL_MOMENT = 0.02;
    const double moment = SMALL_MOMENT * PLANET * RADIUS * RADIUS;
    const auto spun = planet(3.0 * mean_motion, SMALL_MOMENT);
    const auto orbital = [](const Bodies& bodies) {
        return bodies.mass(0) * bodies.pos(0).cross(bodies.vel(0)).z
               + bodies.mass(1) * bodies.pos(1).cross(bodies.vel(1)).z;
    };
    Bodies bodies = initial;
    const std::unique_ptr<Simulation> sim = create_sim(cfg, bodies, spun);
    sim->run();
    while (!sim->is_finished()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    sim->pause();
    const Config::BodyData after = sim->body_data_now(spun)[0].data;
    const double rate_after = *after.spin_rate_rad_s * after.pole->z;
    const double spin_before = moment * 3.0 * mean_motion, spin_after = moment * rate_after;
    const double balance =
            std::abs((spin_after + orbital(bodies)) - (spin_before + orbital(initial)))
            / std::abs(spin_after - spin_before);
    const double start = semi_major_axis(initial), end = semi_major_axis(bodies);
    const double axis = 0.5 * (start + end);
    const double n = std::sqrt(mu / (axis * axis * axis));
    const double mean_spin = 0.5 * (3.0 * mean_motion + rate_after);
    drift_ratio[2] = (end - start) / (6.0 * *spun[0].data.time_lag_s * MOON / PLANET
                                             * std::pow(RADIUS / axis, 5) * n * axis
                                             * (mean_spin - n) * period * ORBITS);
    fmt::println("Tides against the delayed quadrupole: {:.3g} (static), {:.3g} (lag), {:.3g} "
            "(synchronized); a moon drifts out at {:.5f} and in at {:.5f} of the theory's rate; "
            "with the planet's spin taking the torque, the spin changes by {:.3g} of itself, the "
            "orbits and the spin by {:.3g} of that, and the moon drifts out at {:.5f}",
            static_error, lag_error, sync_error, drift_ratio[0], drift_ratio[1],
            (spin_after - spin_before) / spin_before, balance, drift_ratio[2]);
    CHECK(static_error < 1e-12);
    CHECK(lag_error < 1e-5);
    CHECK(sync_error < 1e-8);
    CHECK_NEAR(drift_ratio[0], 1.0, 0.01);
    CHECK_NEAR(drift_ratio[1], 1.0, 0.01);
    CHECK_NEAR(drift_ratio[2], 1.0, 0.01);
    CHECK(spin_after < spin_before);
    CHECK(balance < 1e-8);
}

// Precessing poles (CPU algorithms only): with them, a body with a moment of inertia turns its spin
// by the torques of its harmonics and tides, which the orbits' angular momentum gives up. An Earth
// (J2 = 1.0826e-3, C / M R^2 = 0.3307, a sidereal day, its pole 23.44 degrees from the orbit's) on
// a circular orbit around a Sun, or with a Moon, precesses westwards by (3/2) (J2 M R^2 / (C w))
// cos(23.44) G M / a^3: the Sun's 15.95" and the Moon's 34.71" a year, together 50.66" (the real
// Earth's lunisolar precession is 50.38" a year, the Moon's orbit being inclined and eccentric),
// each within 1e-4 over whole orbits (tolerance 1e-3), which the nutations at twice the orbits'
// frequency average out of. The spin's size grows by the kicks' second order, (precession
// sin(23.44) dt)^2 / 2 a step, 5e-13 in a year of hourly steps (8e-12 every 16 steps), and the
// Moon's and the Earth's orbital angular momenta and the spin add up to the same within 1e-9 of
// what the spin changed by. Over 23 years, a run paused many times ends within 1e-10 of an
// uninterrupted one, its pole within 4e-15 rad of the 4e-3 rad that it turned by. The poles
// evaluated from the spins brought to the positions' time, the fourth-order integrator converges
// at its order with a pole that turns fast. The GPU refuses them.
void test_precessing_poles(SimType simtype) {
    constexpr double SUN = 1.989e30, EARTH = 5.972e24, MOON = 7.346e22, AU = 1.496e11;
    constexpr double MOON_AXIS = 3.844e8, RADIUS = 6.378137e6, J2 = 1.0826e-3, MOMENT = 0.3307;
    constexpr double SPIN_RATE = 7.292115e-5;
    const double tilt = 23.44 * std::numbers::pi / 180.0;
    const Vector pole(std::sin(tilt), 0.0, std::cos(tilt));
    const double moment = MOMENT * EARTH * RADIUS * RADIUS;
    // The Earth on a circular orbit around a body of `mass`, `axis` away, the Earth second
    const auto pair = [](double mass, double axis) {
        const double speed = std::sqrt(G * (mass + EARTH) / axis);
        const double share = EARTH / (mass + EARTH);
        return Bodies({"other", "Earth"}, {mass, EARTH},
                {{-share * axis, 0.0, 0.0}, {(1.0 - share) * axis, 0.0, 0.0}},
                {{0.0, -share * speed, 0.0}, {0.0, (1.0 - share) * speed, 0.0}});
    };
    const auto earth = body_data({.radius_m = RADIUS, .zonal = {J2}, .pole = pole,
            .spin_rate_rad_s = SPIN_RATE, .moment_of_inertia = MOMENT}, 1);
    const Config::Simulation cfg = sim_config(simtype, 3600.0, 8766);  // a year of hours
    if (simtype == SimType::BARNES_HUT_GPU) {
        Bodies bodies = pair(SUN, AU);
        CHECK_THROWS(create_sim(cfg, bodies, earth));
        return;
    }
    const auto run = [&](Bodies& bodies, const Config::Simulation& run_cfg, bool paused) {
        const std::unique_ptr<Simulation> sim = create_sim(run_cfg, bodies, earth);
        uint32_t pauses = 0;
        sim->run();
        while (!sim->is_finished()) {
            std::this_thread::sleep_for(std::chrono::microseconds(paused ? 200 : 1000));
            if (paused) {
                sim->pause();
                pauses += !sim->is_finished();
                sim->run();
            }
        }
        sim->pause();
        sim->rethrow_error();
        CHECK(!paused || pauses >= 10);
        return sim->body_data_now(earth)[0].data;
    };
    const auto angular = [](const Bodies& b) {
        Vector sum;
        for (uint64_t i = 0; i < b.n; i++) {
            sum += b.mass(i) * b.pos(i).cross(b.vel(i));
        }
        return sum;
    };
    constexpr double ARCSECONDS = 180.0 / std::numbers::pi * 3600.0;
    constexpr double YEAR = 365.25 * 86400.0;
    double size_change = 0.0, balance = 0.0;
    // Over whole orbits, which the nutations at twice the orbits' frequency average out of
    for (const auto& [name, mass, axis, orbits] :
            {std::tuple{"Sun", SUN, AU, 1}, {"Moon", MOON, MOON_AXIS, 13}}) {
        const Bodies initial = pair(mass, axis);
        const double duration = orbits * 2.0 * std::numbers::pi
                                 * std::sqrt(axis * axis * axis / (G * (mass + EARTH)));
        Config::Simulation orbits_cfg = cfg;
        orbits_cfg.timestep = duration / static_cast<double>(cfg.iterations);
        Bodies bodies = initial;
        const Config::BodyData after = run(bodies, orbits_cfg, false);
        const double precession = std::atan2(after.pole->y, after.pole->x) * YEAR / duration;
        const double expected = -1.5 * J2 * EARTH * RADIUS * RADIUS / (moment * SPIN_RATE)
                                * std::cos(tilt) * G * mass / (axis * axis * axis) * YEAR;
        const Vector spin_before = moment * SPIN_RATE * pole;
        const Vector spin_after = moment * *after.spin_rate_rad_s * *after.pole;
        fmt::println("By the {}: the pole precesses by {:.4f}\" in a year, expected {:.4f}\" "
                "(ratio {:.6f})", name, precession * ARCSECONDS, expected * ARCSECONDS,
                precession / expected);
        CHECK(all_finite(bodies));
        CHECK_NEAR(precession / expected, 1.0, 0.001);
        size_change = std::max(size_change, std::abs(*after.spin_rate_rad_s / SPIN_RATE - 1.0));
        if (std::string_view(name) == "Moon") {
            balance = ((angular(bodies) + spin_after) - (angular(initial) + spin_before)).length()
                      / (spin_after - spin_before).length();
        }
    }

    // A pole that a star turns fast, and a moon that feels it: a planet of J2 0.015, 0.05 AU from a
    // star, its pole 18 degrees from its orbit's and spinning in 10 hours, turns by 1 degree in the
    // four days that its moon, 3 radii out and 20 degrees from its equator, goes round 15 times in.
    // With the fourth-order integrator, the moon's error falls by 16.2-16.7 times from 20 s steps
    // to 10 s (against 2.5 s), while the pole evaluated from the spin as it lags the positions,
    // unsynchronized, made it 2.9; every 16 steps the impulse splitting's second order dominates
    // (4.2) either way
    constexpr double STAR = 2e30, PLANET = 1e28, FAST_RADIUS = 7e7, SATELLITE = 1e23;
    constexpr double PLANET_AXIS = 7.5e9, SATELLITE_AXIS = 3.0 * FAST_RADIUS;
    const double planet_speed = std::sqrt(G * (STAR + PLANET) / PLANET_AXIS);
    const double satellite_speed = std::sqrt(G * (PLANET + SATELLITE) / SATELLITE_AXIS);
    const Vector fast_pole = Vector(0.1, 0.3, 0.95).normalized();
    const Vector equator_x = fast_pole.cross(Vector(0.0, 0.0, 1.0)).normalized();
    const Vector equator_y = fast_pole.cross(equator_x);
    const double satellite_tilt = 20.0 * std::numbers::pi / 180.0;
    const Bodies fast_initial({"star", "planet", "moon"}, {STAR, PLANET, SATELLITE},
            {{}, {PLANET_AXIS, 0.0, 0.0},
                    Vector(PLANET_AXIS, 0.0, 0.0) + SATELLITE_AXIS * equator_x},
            {{}, {0.0, planet_speed, 0.0},
                    Vector(0.0, planet_speed, 0.0)
                            + satellite_speed
                                      * (std::cos(satellite_tilt) * equator_y
                                              + std::sin(satellite_tilt) * fast_pole)});
    const auto fast_planet = body_data({.radius_m = FAST_RADIUS, .zonal = {0.015},
            .pole = fast_pole, .spin_rate_rad_s = 1.7e-4, .moment_of_inertia = 0.25}, 1);
    const auto moon_after = [&](double timestep) {
        Config::Simulation fast_cfg = cfg;
        fast_cfg.realism.fourth_order = true;
        fast_cfg.timestep = timestep;
        fast_cfg.iterations = static_cast<uint64_t>(3.5e5 / timestep);
        Bodies bodies = fast_initial;
        simulate(fast_cfg, bodies, fast_planet);
        return bodies.pos(2) - bodies.pos(1);
    };
    const Vector fine = moon_after(2.5);
    const double convergence =
            (moon_after(20.0) - fine).length() / (moon_after(10.0) - fine).length();

    // Paused many times: the Earth and the Moon for 23 years
    Config::Simulation long_cfg = cfg;
    long_cfg.iterations = 200000;
    Bodies uninterrupted = pair(MOON, MOON_AXIS), interrupted = uninterrupted;
    const Config::BodyData pole_uninterrupted = run(uninterrupted, long_cfg, false);
    const Config::BodyData pole_interrupted = run(interrupted, long_cfg, true);
    const double pause_difference =
            relative_difference(pair(MOON, MOON_AXIS), uninterrupted, interrupted);
    const double pole_difference = (*pole_interrupted.pole - *pole_uninterrupted.pole).length();

    fmt::println("The spin's size changes by {:.3g}, the angular momentum by {:.3g} of what the "
            "spin changed by; paused, {:.3g} and the pole by {:.3g} rad; a fast precession's "
            "error falls {:.3g} times when the step halves", size_change, balance,
            pause_difference, pole_difference, convergence);
    CHECK(size_change < 5e-11);
    CHECK(balance < 1e-8);
    CHECK(convergence > (extra_force_interval == 1 ? 8.0 : 3.0));
    CHECK(pause_difference < 1e-9);
    CHECK(pole_difference < 1e-13);
}
}  // namespace


// test-simulation <test> <algorithm> [interval [order]], e.g. test-simulation orbit
// "Barnes-Hut GPU": the extra forces every `interval` steps, every step by default, with the
// integrator of `order` 2 (the leapfrog, by default) or 4
int main(int argc, const char* argv[]) {
    Log::verbosity = Log::Verbosity::WARNING;
    std::map<std::string_view, void (*)(SimType)> tests = {{"orbit", test_orbit},
            {"agreement", test_agreement}, {"pause", test_pause},
            {"degenerate", test_degenerate}, {"planar", test_planar},
            {"accuracy", test_accuracy}, {"moons", test_moons}, {"particles", test_particles},
            {"relativity", test_relativity}, {"oblateness", test_oblateness},
            {"reactions", test_reactions}, {"realism", test_realism}, {"cadence", test_cadence},
            {"integrator", test_integrator}, {"all-pairs-relativity", test_all_pairs_relativity},
            {"tiny-kicks", test_tiny_kicks}, {"tesseral", test_tesseral},
            {"tides", test_tides}, {"precessing-poles", test_precessing_poles},
            {"lockstep", test_lockstep}, {"stats", test_stats}, {"live", test_live}};
#ifdef NBODY_CUDA
    tests.emplace("direct", test_direct);
#endif
    Config::Simulation algorithm{};
    algorithm.simtype_str = argc >= 3 ? argv[2] : "";
    const uint64_t interval = argc >= 4 ? std::strtoull(argv[3], nullptr, 10) : 1;
    const std::string_view order = argc == 5 ? argv[4] : "2";
    if (argc < 3 || argc > 5 || !tests.contains(argv[1]) || !algorithm.parse_simtype()
            || !(interval >= 1 && interval <= 1000) || !(order == "2" || order == "4")) {
        fmt::println("Usage: {} orbit|agreement|pause|degenerate|planar|accuracy|moons|particles|"
                "relativity|oblateness|reactions|realism|cadence|integrator|all-pairs-relativity|"
                "tiny-kicks|tesseral|tides|precessing-poles|lockstep|stats|live|direct <algorithm> "
                "[interval [2|4]]",
                argv[0]);
        return 2;
    }
    extra_force_interval = static_cast<uint32_t>(interval);
    fourth_order = order == "4";
    try {
        tests.at(argv[1])(algorithm.simtype);
    }
    catch (const std::exception& e) {
        fmt::println("Error: {}", e.what());
        return 1;
    }
    return Check::result();
}
