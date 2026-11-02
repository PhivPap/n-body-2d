#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <memory>
#include <numbers>
#include <random>
#include <string>
#include <string_view>
#include <thread>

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

// `iterations` steps of `timestep`, with theta = 0.5, no softening and one thread
Config::Simulation sim_config(SimType simtype, double timestep, uint64_t iterations) {
    return {.timestep = timestep, .iterations = iterations, .simtype_str = "", .simtype = simtype,
            .theta = 0.5, .softening_factor = std::nullopt, .softening_length_m = 0.0,
            .threads = 1};
}

std::unique_ptr<Simulation> create_sim(const Config::Simulation& cfg, Bodies& bodies) {
    switch (cfg.simtype) {
    case SimType::ALL_PAIRS:
        return std::make_unique<AllPairsSim>(cfg, bodies);
    case SimType::BARNES_HUT:
        return std::make_unique<BarnesHut>(cfg, bodies);
    case SimType::BARNES_HUT_GPU:
#ifdef NBODY_CUDA
        return std::make_unique<BarnesHutCuda>(cfg, bodies);
#endif
        break;
    }
    throw std::runtime_error("Algorithm not built");
}

// Runs the simulation of `bodies` until it finished
void simulate(const Config::Simulation& cfg, Bodies& bodies) {
    const std::unique_ptr<Simulation> sim = create_sim(cfg, bodies);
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

// A star with ten planets 0.4 to 40 AU away in all directions, each with three moons 1e7 to 2e9 m
// from it, at rest: groups of 32 consecutive bodies span the system, while a moon is a millionth
// of it from its planet. Among `particles` small bodies 0.3 to 45 AU from the star, if any: every
// 50th an asteroid of 1e15 to 1e20 kg, alone among them, the others massless.
Bodies moon_system(uint64_t seed, uint32_t particles = 0) {
    constexpr double AU = 1.496e11;  // m
    std::mt19937_64 rng(seed);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    std::vector<std::string> id = {"star"};
    std::vector<double> mass = {SOLAR_MASS};
    std::vector<Vector> pos = {Vector()};
    for (int planet = 0; planet < 10; planet++) {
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

// Largest difference of the positions, and of the velocities, of two runs from `initial`, relative
// to the largest change in position, and in velocity, of the reference run
double relative_difference(const Bodies& initial, const Bodies& reference, const Bodies& bodies) {
    double pos_diff = 0.0, pos_change = 0.0, vel_diff = 0.0, vel_change = 0.0;
    for (uint64_t i = 0; i < initial.n; i++) {
        pos_diff = std::max(pos_diff, (bodies.pos(i) - reference.pos(i)).length());
        pos_change = std::max(pos_change, (reference.pos(i) - initial.pos(i)).length());
        vel_diff = std::max(vel_diff, (bodies.vel(i) - reference.vel(i)).length());
        vel_change = std::max(vel_change, (reference.vel(i) - initial.vel(i)).length());
    }
    return std::max(pos_diff / pos_change, vel_diff / vel_change);
}

// Relative errors of the accelerations that one step of `timestep` from rest gave `bodies` (their
// velocities over the timestep) against exact sums with the same softening, smallest first
std::vector<double> force_errors(const Bodies& initial, const Bodies& bodies, double timestep,
        double softening) {
    std::vector<double> errors;
    for (uint64_t i = 0; i < initial.n; i++) {
        Vector exact;
        for (uint64_t j = 0; j < initial.n; j++) {
            if (j != i) {
                const Vector diff = initial.pos(j) - initial.pos(i);
                const double softened_dist_sq = diff.lengthSquared() + softening * softening;
                exact += G * initial.mass(j) / (softened_dist_sq * std::sqrt(softened_dist_sq))
                         * diff;
            }
        }
        errors.push_back((bodies.vel(i) / timestep - exact).length() / exact.length());
    }
    std::sort(errors.begin(), errors.end());
    return errors;
}

// A massless probe on a circular orbit around a star, inclined by 30 degrees, at 300 steps per
// orbit, both moving along at the orbital speed. Leapfrog's orbit is circular again after whole
// orbits (eccentricity 5e-7 after 20, while velocities half a step behind the positions would give
// 1e-2), in its plane.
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
    CHECK_NEAR(inclination, INCLINATION, 1e-6);
    // The star moved for the whole time
    const double distance = speed * period * ORBITS;
    CHECK_NEAR(bodies.pos(0).x, distance, 1e-9 * distance);
}

// With theta = 0 the trees open every node, so they sum the same pulls as All Pairs
void test_agreement(SimType simtype) {
    const Bodies initial = random_bodies(1000, 1);
    Config::Simulation reference_cfg = sim_config(SimType::ALL_PAIRS, TIMESTEP, 20);
    reference_cfg.theta = 0.0;
    reference_cfg.softening_length_m = SOFTENING;
    Bodies reference = initial;
    simulate(reference_cfg, reference);
    Config::Simulation cfg = reference_cfg;
    cfg.simtype = simtype;
    cfg.threads = 2;
    Bodies bodies = initial;
    simulate(cfg, bodies);

    const double difference = relative_difference(initial, reference, bodies);
    // The CPU tree only differs by rounding (1e-13). The GPU tree sums single precision forces,
    // between positions relative to its groups' first bodies: it differs by 6e-7, while theta = 0.1
    // already makes 1.6e-5.
    const double tolerance = simtype == SimType::BARNES_HUT_GPU ? 1e-6 : 1e-9;
    fmt::println("Difference to All Pairs: {:.3g} (tolerance {:g})", difference, tolerance);
    CHECK(all_finite(bodies));
    CHECK(difference < tolerance);
}

// Pausing brings the velocities in sync with half a kick and resuming starts with the other half,
// so a run that is paused many times only differs from an uninterrupted one by rounding
void test_pause(SimType simtype) {
    const Bodies initial = random_bodies(1000, 2);
    Config::Simulation cfg = sim_config(simtype, TIMESTEP, 300);
    cfg.softening_length_m = SOFTENING;
    cfg.threads = 2;
    Bodies uninterrupted = initial;
    simulate(cfg, uninterrupted);

    Bodies bodies = initial;
    uint32_t pauses = 0;  // that interrupted the run
    {
        const std::unique_ptr<Simulation> sim = create_sim(cfg, bodies);
        sim->run();
        while (!sim->is_finished()) {
            std::this_thread::sleep_for(std::chrono::microseconds(200));
            sim->pause();
            if (!sim->is_finished()) {
                pauses++;
            }
            sim->run();
        }
        sim->pause();
        sim->rethrow_error();
    }

    const double difference = relative_difference(initial, uninterrupted, bodies);
    fmt::println("Difference after {} pauses: {:.3g}", pauses, difference);
    CHECK(pauses >= 10);
    CHECK(all_finite(bodies));
    CHECK(difference < 1e-9);
}

// No bodies or a single one, massless bodies, bodies in the same place, on a line or in a plane,
// without softening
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
    // same place
    Bodies system({"star", "planet-a", "planet-b", "dust-a", "dust-b", "dust-c"},
            {SOLAR_MASS, 6e24, 6e24, 0.0, 0.0, 0.0},
            {{0.0, 0.0, 0.0}, {1.5e11, 0.0, 1e9}, {1.5e11, 0.0, 1e9}, {0.0, 0.0, 0.0},
                    {-1e11, 5e10, -2e10}, {-1e11, 5e10, -2e10}},
            {{0.0, 0.0, 0.0}, {0.0, 3e4, 1e3}, {0.0, 3e4, 1e3}, {0.0, 0.0, 0.0},
                    {1e4, 3e4, 2e3}, {1e4, 3e4, 2e3}});
    simulate(cfg, system);
    CHECK(all_finite(system));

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

    // Neither do bodies in the same place, which stay there
    Bodies coincident({"a", "b", "c"}, {SOLAR_MASS, SOLAR_MASS, 0.0},
            {{1e11, -1e11, 3e10}, {1e11, -1e11, 3e10}, {1e11, -1e11, 3e10}},
            {{0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}});
    const Bodies coincident_initial = coincident;
    simulate(cfg, coincident);
    for (uint64_t i = 0; i < coincident.n; i++) {
        CHECK(coincident.pos(i) == coincident_initial.pos(i));
        CHECK(coincident.vel(i) == coincident_initial.vel(i));
    }

    // Stars on the z axis stay exactly on it, their bounding box being a line
    Bodies line = random_bodies(10, 3);
    for (uint64_t i = 0; i < line.n; i++) {
        line.pos(i).x = line.pos(i).y = line.vel(i).x = line.vel(i).y = 0.0;
    }
    simulate(cfg, line);
    CHECK(all_finite(line));
    for (uint64_t i = 0; i < line.n; i++) {
        CHECK(line.pos(i).x == 0.0 && line.pos(i).y == 0.0);
        CHECK(line.vel(i).x == 0.0 && line.vel(i).y == 0.0);
    }

    // Stars in the plane z = 3e10 m stay in it, their bounding box being flat. To rounding: the
    // CPU tree's centers of mass may be an ulp out of it.
    Bodies plane = random_bodies(50, 4);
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
// to rounding, in single precision relative to the separation on the GPU, although its groups of
// consecutive bodies span the system (their separations relative to the group's size put the
// moons' pulls 3e-2 out). One step of a microsecond from rest, which moves no body by more than
// 1e-12 m (a millisecond's moved some by an ulp of their positions, 3e-12 out).
void test_moons(SimType simtype) {
    const Bodies initial = moon_system(7);
    Config::Simulation cfg = sim_config(simtype, 1e-6, 1);
    cfg.theta = 0.0;
    Bodies bodies = initial;
    simulate(cfg, bodies);

    const double max_error = force_errors(initial, bodies, cfg.timestep, 0.0).back();
    const double tolerance = simtype == SimType::BARNES_HUT_GPU ? 1e-5 : 1e-12;
    fmt::println("Largest force error: {:.3g} (tolerance {:g})", max_error, tolerance);
    CHECK(all_finite(bodies));
    CHECK(max_error < tolerance);
}

// Massless particles pull nothing, so the trees skip their cells. At theta = 0 every body still
// feels exactly the pulls of the star, the planets, the moons and the asteroids among them (down to
// 5e-16 of the star's mass). One step of a microsecond from rest, as in test_moons().
void test_particles(SimType simtype) {
    const Bodies initial = moon_system(8, 5000);
    Config::Simulation cfg = sim_config(simtype, 1e-6, 1);
    cfg.theta = 0.0;
    cfg.threads = 2;
    Bodies bodies = initial;
    simulate(cfg, bodies);

    const double max_error = force_errors(initial, bodies, cfg.timestep, 0.0).back();
    // On the GPU a moon among the particles is 2e-5 out: its group of consecutive bodies, a few
    // hundred times wider than the moon's distance from its planet, isn't spread out enough to be
    // retried (see test_moons()). Leaving out the moons' pulls makes 3e-2 to 1, the asteroids'
    // alone 7e-8.
    const double tolerance = simtype == SimType::BARNES_HUT_GPU ? 1e-4 : 1e-12;
    fmt::println("Largest force error: {:.3g} (tolerance {:g})", max_error, tolerance);
    CHECK(all_finite(bodies));
    CHECK(max_error < tolerance);
}
}  // namespace


// test-simulation <test> <algorithm>, e.g. test-simulation orbit "Barnes-Hut GPU"
int main(int argc, const char* argv[]) {
    Log::verbosity = Log::Verbosity::WARNING;
    const std::map<std::string_view, void (*)(SimType)> tests = {{"orbit", test_orbit},
            {"agreement", test_agreement}, {"pause", test_pause},
            {"degenerate", test_degenerate}, {"planar", test_planar},
            {"accuracy", test_accuracy}, {"moons", test_moons}, {"particles", test_particles}};
    Config::Simulation algorithm{};
    algorithm.simtype_str = argc == 3 ? argv[2] : "";
    if (argc != 3 || !tests.contains(argv[1]) || !algorithm.parse_simtype()) {
        fmt::println("Usage: {} orbit|agreement|pause|degenerate|planar|accuracy|moons|particles "
                "<algorithm>", argv[0]);
        return 2;
    }
    try {
        tests.at(argv[1])(algorithm.simtype);
    }
    catch (const std::exception& e) {
        fmt::println("Error: {}", e.what());
        return 1;
    }
    return Check::result();
}
