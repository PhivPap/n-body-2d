#include <random>
#include <string>
#include <vector>

#include "Check.hpp"
#include "Logger/Logger.hpp"
#include "Simulation/Softening.hpp"

using Vector = sf::Vector3<double>;


namespace {
Bodies at(std::vector<Vector> pos) {
    std::vector<std::string> id;
    for (size_t i = 0; i < pos.size(); i++) {
        id.push_back(std::to_string(i));
    }
    const size_t n = pos.size();
    return Bodies(std::move(id), std::vector<double>(n, 1.0), std::move(pos),
            std::vector<Vector>(n));
}

Config::Simulation by_factor(double factor) {
    Config::Simulation cfg{};
    cfg.softening_factor = factor;
    return cfg;
}

// The config's length as it is, or its factor of the mean distance, if there is any
void test_length_and_factor() {
    const Bodies triangle = at({{0.0, 0.0, 1e9}, {3e9, 0.0, 1e9}, {3e9, 0.0, 5e9}});
    Config::Simulation cfg{};
    cfg.softening_length_m = 123.0;
    CHECK(plummer_softening(triangle, cfg) == 123.0);
    // Sides of 3, 4 and 5
    CHECK_NEAR(plummer_softening(triangle, by_factor(0.1)), 4e8, 1e-6);
    CHECK(plummer_softening(triangle, by_factor(0.0)) == 0.0);
    CHECK(plummer_softening(at({}), by_factor(0.1)) == 0.0);
    CHECK(plummer_softening(at({{1.0, 2.0, 3.0}}), by_factor(0.1)) == 0.0);
}

// Of 400 bodies spread over a cube, the mean distance over every pair, which is 0.6617 of its side
// for as many as one likes, and over random pairs, the same every time, within 3% of it
void test_samples() {
    std::mt19937_64 rng(5);
    std::uniform_real_distribution<double> uniform(0.0, 1e12);
    std::vector<Vector> pos;
    for (int i = 0; i < 400; i++) {
        pos.emplace_back(uniform(rng), uniform(rng), uniform(rng));
    }
    const Bodies cube = at(std::move(pos));
    const double exact = plummer_softening(cube, by_factor(0.1), 400 * 400);
    CHECK_NEAR(exact, 0.1 * 0.6617e12, 0.03 * 0.1 * 0.6617e12);
    const double sampled = plummer_softening(cube, by_factor(0.1), 400 * 400 - 1);
    CHECK_NEAR(sampled, exact, 0.03 * exact);
    CHECK(sampled != exact);
    CHECK(plummer_softening(cube, by_factor(0.1), 400 * 400 - 1) == sampled);
}
}  // namespace


int main() {
    Log::verbosity = Log::Verbosity::WARNING;
    test_length_and_factor();
    test_samples();
    return Check::result();
}
