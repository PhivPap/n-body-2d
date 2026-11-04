#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "argparse/argparse.hpp"
#include "InputOutput/InputOutput.hpp"
#include "Logger/Logger.hpp"
#include "nlohmann/json.hpp"
#include "Simulation/AllPairs.hpp"
#include "Simulation/BarnesHut.hpp"
#ifdef NBODY_CUDA
#include "Simulation/BarnesHutCuda.hpp"
#endif

using SimType = Config::Simulation::SimType;
using Vector = sf::Vector3<double>;
using json = nlohmann::ordered_json;


namespace {
constexpr double G = Constants::Simulation::G;
// A first estimate of the speed comes from runs of at least this long (s)
constexpr double CALIBRATION_S = 0.2;
// The accuracy's step from rest moves no body by more than this fraction of the bodies' bounding
// box: far below a position's rounding (1e-16 of the box), so the accelerations after the drift
// are those before it, to rounding
constexpr double MAX_DISPLACEMENT_FRACTION = 1e-24;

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

// Runs `iterations` steps of `bodies` as the app does, and returns the seconds from run() until
// the simulation finished
double simulate(const Config::Simulation& cfg, Bodies& bodies, uint64_t iterations,
        const std::vector<Config::IndexedBodyData>& body_data) {
    Config::Simulation run_cfg = cfg;
    run_cfg.iterations = iterations;
    const std::unique_ptr<Simulation> sim = create_sim(run_cfg, bodies, body_data);
    const auto start = std::chrono::steady_clock::now();
    sim->run();
    while (!sim->is_finished()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    sim->pause();
    sim->rethrow_error();
    return elapsed.count();
}

// Steps per second of `iterations` steps from the initial state
double steps_per_s(const Config::Simulation& cfg, const Bodies& initial, uint64_t iterations,
        const std::vector<Config::IndexedBodyData>& body_data) {
    Bodies bodies = initial;
    return iterations / simulate(cfg, bodies, iterations, body_data);
}

// Every body's acceleration (m/s^2), from one step of `timestep` from rest: the velocity over the
// timestep after the closing half kick, which is the mean of the accelerations before and after
// the drift
std::vector<Vector> step_from_rest(const Config::Simulation& cfg, const Bodies& initial,
        double timestep) {
    Config::Simulation step_cfg = cfg;
    step_cfg.timestep = timestep;
    Bodies bodies = initial;
    std::fill_n(bodies.vel_data(), bodies.n, Vector());
    simulate(step_cfg, bodies, 1, {});
    std::vector<Vector> acc(bodies.n);
    for (uint64_t i = 0; i < bodies.n; i++) {
        acc[i] = bodies.vel(i) / timestep;
    }
    return acc;
}

// Exact accelerations (m/s^2) of the bodies `sample`: direct sums in double precision with the
// simulation's Plummer softening, shared by all cores
std::vector<Vector> exact_accelerations(const Bodies& bodies, const std::vector<uint64_t>& sample,
        double epsilon_squared) {
    std::vector<Vector> acc(sample.size());
    const uint32_t n_threads = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::thread> threads;
    for (uint32_t t = 0; t < n_threads; t++) {
        threads.emplace_back([&, t] {
            for (size_t s = t; s < sample.size(); s += n_threads) {
                const uint64_t i = sample[s];
                Vector a;
                for (uint64_t j = 0; j < bodies.n; j++) {
                    if (j != i) {
                        const Vector diff = bodies.pos(j) - bodies.pos(i);
                        const double softened_dist_sq = diff.lengthSquared() + epsilon_squared;
                        a += G * bodies.mass(j) / (softened_dist_sq * std::sqrt(softened_dist_sq))
                             * diff;
                    }
                }
                acc[s] = a;
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    return acc;
}

// The `q` quantile of `values` by nearest rank, NaN without values
double quantile(std::vector<double> values, double q) {
    if (values.empty()) {
        return NAN;
    }
    std::sort(values.begin(), values.end());
    return values[static_cast<size_t>(std::round(q * (values.size() - 1)))];
}

json inputs(const std::string& mode, const std::string& csv, const Bodies& bodies,
        const Config::Simulation& cfg) {
    return {{"mode", mode}, {"csv", csv}, {"n", bodies.n}, {"algorithm", cfg.simtype_str},
            {"theta", cfg.theta}, {"softening_m", *cfg.softening_length_m},
            {"threads", cfg.threads}};
}

// Steps per second, after a warm-up: `repeat` runs of about `seconds`, each from the CSV's state
json measure_speed(const Config::Simulation& cfg, const Bodies& initial,
        const std::vector<Config::IndexedBodyData>& body_data, double seconds, double warmup_s,
        uint32_t repeat) {
    uint64_t iterations = 1;
    double elapsed;
    while (true) {
        Bodies bodies = initial;
        elapsed = simulate(cfg, bodies, iterations, body_data);
        if (elapsed >= CALIBRATION_S) {
            break;
        }
        iterations *= 4;
    }
    const double estimate = iterations / elapsed;
    if (warmup_s > 0.0) {
        steps_per_s(cfg, initial, std::max<uint64_t>(1, std::llround(estimate * warmup_s)),
                body_data);
    }
    const uint64_t run_iterations = std::max<uint64_t>(1, std::llround(estimate * seconds));
    std::vector<double> runs;
    for (uint32_t r = 0; r < repeat; r++) {
        runs.push_back(steps_per_s(cfg, initial, run_iterations, body_data));
    }
    return {{"timestep_s", cfg.timestep}, {"steps", run_iterations}, {"steps_per_s", runs},
            {"best_steps_per_s", *std::max_element(runs.begin(), runs.end())}};
}

// Force errors against exact sums for `samples` bodies spread evenly over the indices
json measure_accuracy(const Config::Simulation& cfg, const Bodies& initial, uint64_t samples) {
    Vector min = initial.pos(0), max = initial.pos(0);
    for (uint64_t i = 1; i < initial.n; i++) {
        const Vector& p = initial.pos(i);
        min = {std::min(min.x, p.x), std::min(min.y, p.y), std::min(min.z, p.z)};
        max = {std::max(max.x, p.x), std::max(max.y, p.y), std::max(max.z, p.z)};
    }
    const double max_displacement = MAX_DISPLACEMENT_FRACTION
                                    * std::max({max.x - min.x, max.y - min.y, max.z - min.z});

    // A displacement is half the timestep squared times the acceleration: the first step measures
    // the largest acceleration, and its timestep shrinks until no body moves too far
    double timestep = 1.0;
    std::vector<Vector> acc;
    double displacement;
    while (true) {
        acc = step_from_rest(cfg, initial, timestep);
        double max_acc = 0.0;
        for (const Vector& a : acc) {
            max_acc = std::max(max_acc, a.length());
        }
        displacement = 0.5 * timestep * timestep * max_acc;
        if (!(displacement > max_displacement)) {
            break;
        }
        timestep *= 0.5 * std::sqrt(max_displacement / displacement);
    }

    std::vector<uint64_t> sample;
    for (uint64_t s = 0; s < std::min(samples, initial.n); s++) {
        sample.push_back(s * initial.n / std::min(samples, initial.n));
    }
    const double epsilon_squared = std::max(*cfg.softening_length_m * *cfg.softening_length_m,
            Constants::Simulation::MIN_EPSILON_SQUARED);
    const std::vector<Vector> exact = exact_accelerations(initial, sample, epsilon_squared);
    std::vector<double> relative;
    double error_sq_sum = 0.0, acc_sq_sum = 0.0;
    for (size_t s = 0; s < sample.size(); s++) {
        const double error = (acc[sample[s]] - exact[s]).length();
        error_sq_sum += error * error;
        acc_sq_sum += exact[s].lengthSquared();
        if (exact[s] != Vector()) {
            relative.push_back(error / exact[s].length());
        }
    }
    return {{"timestep_s", timestep}, {"max_displacement_m", displacement},
            {"samples", sample.size()}, {"median_error", quantile(relative, 0.5)},
            {"p99_error", quantile(relative, 0.99)},
            {"rms_error", std::sqrt(error_sq_sum / acc_sq_sum)}};
}

void add_simulation_arguments(argparse::ArgumentParser& parser) {
    parser.add_argument("csv").help("universe CSV");
    parser.add_argument("algorithm").help("\"All Pairs\", Barnes-Hut or \"Barnes-Hut GPU\"");
    parser.add_argument("theta").help("opening angle of the trees").scan<'g', double>();
    parser.add_argument("softening_m").help("Plummer softening length (m)").scan<'g', double>();
}

// The realism options of a comma-separated list on, the others off, with the extra forces every
// `interval` steps
Config::Simulation::Realism realism_options(const std::string& list, uint32_t interval) {
    Config::Simulation::Realism realism{.relativity = false, .all_pairs_relativity = false,
            .oblateness = false, .precessing_poles = false, .tesseral = false, .tides = false,
            .fourth_order = false, .extra_force_interval = interval};
    if (!realism.override_with({.options = Config::RealismOverrides::options_from_list(list)})) {
        throw std::runtime_error("Unknown realism options in `" + list + "`");
    }
    return realism;
}

void add_threads_argument(argparse::ArgumentParser& parser) {
    parser.add_argument("--threads")
            .help("threads of the CPU Barnes-Hut")
            .default_value(static_cast<uint16_t>(std::clamp(std::thread::hardware_concurrency(),
                    1u, static_cast<unsigned>(Constants::Simulation::THREADS_RANGE.second))))
            .scan<'u', uint16_t>();
}
}  // namespace


// bench speed|accuracy <csv> <algorithm> <theta> <softening_m> ...: the simulation's speed, or its
// force errors, on a universe CSV. Prints one JSON line.
int main(int argc, const char* argv[]) {
    Log::verbosity = Log::Verbosity::WARNING;
    argparse::ArgumentParser bench("bench");
    argparse::ArgumentParser speed("speed");
    speed.add_description("Steps per second, run as the app runs a simulation: after a warm-up, "
                          "the best of `repeat` runs from the CSV's state");
    add_simulation_arguments(speed);
    speed.add_argument("timestep_s").help("timestep (s)").scan<'g', double>();
    add_threads_argument(speed);
    speed.add_argument("--seconds").help("length of a run (s)").default_value(2.0)
            .scan<'g', double>();
    speed.add_argument("--warmup").help("warm-up (s)").default_value(1.0).scan<'g', double>();
    speed.add_argument("--repeat").help("runs").default_value(3u).scan<'u', uint32_t>();
    speed.add_argument("--bodies").help("config whose Bodies section the simulation takes: "
                                        "radii, relativity, zonal harmonics and poles");
    std::string options;
    for (const Config::Simulation::Realism::Option& option : Config::Simulation::Realism::OPTIONS) {
        options += fmt::format("{}{}", options.empty() ? "" : ", ", option.name);
    }
    speed.add_argument("--realism").help("the realism options, comma-separated: " + options)
            .default_value(std::string());
    speed.add_argument("--extra-force-interval").help("steps between the extra forces' evaluations")
            .default_value(1u).scan<'u', uint32_t>();
    argparse::ArgumentParser accuracy("accuracy");
    accuracy.add_description("Relative force errors against exact sums: median, 99th percentile, "
                             "and the RMS error over the RMS acceleration");
    add_simulation_arguments(accuracy);
    add_threads_argument(accuracy);
    accuracy.add_argument("--samples").help("bodies compared, spread over the indices")
            .default_value(uint64_t{2000}).scan<'u', uint64_t>();
    bench.add_subparser(speed);
    bench.add_subparser(accuracy);
    try {
        bench.parse_args(argc, argv);
    }
    catch (const std::exception& e) {
        fmt::println("{}\n{}", e.what(), bench.help().str());
        return 2;
    }
    if (!bench.is_subcommand_used(speed) && !bench.is_subcommand_used(accuracy)) {
        fmt::println("{}", bench.help().str());
        return 2;
    }
    const argparse::ArgumentParser& args = bench.is_subcommand_used(speed) ? speed : accuracy;

    try {
        Config::Simulation cfg{.timestep = 1.0, .iterations = 0,
                .simtype_str = args.get("algorithm"), .theta = args.get<double>("theta"),
                .softening_factor = std::nullopt,
                .softening_length_m = args.get<double>("softening_m"),
                .threads = args.get<uint16_t>("--threads"), .realism = realism_options("", 1)};
        if (&args == &speed) {
            cfg.timestep = args.get<double>("timestep_s");
            cfg.realism = realism_options(args.get("--realism"),
                    args.get<uint32_t>("--extra-force-interval"));
        }
        if (!cfg.validate()) {
            return 1;
        }
        const std::string csv = args.get("csv");
        const Bodies initial = IO::parse_csv(csv, false);
        json result;
        if (&args == &speed) {
            const auto bodies_config = args.present("--bodies");
            const std::vector<Config::IndexedBodyData> body_data = bodies_config
                    ? Config::index_body_data(Config::read_body_data(*bodies_config), initial)
                    : std::vector<Config::IndexedBodyData>();
            result = inputs("speed", csv, initial, cfg);
            result["bodies"] = bodies_config ? json(*bodies_config) : json();
            result["realism"] = args.get("--realism");
            result["extra_force_interval"] = cfg.realism.extra_force_interval;
            result.update(measure_speed(cfg, initial, body_data, args.get<double>("--seconds"),
                    args.get<double>("--warmup"), args.get<uint32_t>("--repeat")));
        }
        else {
            if (initial.n < 2) {
                throw std::runtime_error("The accuracy needs at least two bodies");
            }
            result = inputs("accuracy", csv, initial, cfg);
            result.update(measure_accuracy(cfg, initial, args.get<uint64_t>("--samples")));
        }
        fmt::println("{}", result.dump());
    }
    catch (const std::exception& e) {
        fmt::println("Error: {}", e.what());
        return 1;
    }
    return 0;
}
