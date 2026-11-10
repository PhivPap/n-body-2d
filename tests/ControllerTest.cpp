#include <optional>

#include "Check.hpp"
#include "Constants/Constants.hpp"
#include "Controller/Timestep.hpp"

using namespace Constants::Simulation;


namespace {
// The keys' timestep: a factor a press within the range, and up to a scenario's largest
void test_timestep() {
    // Without a scenario's limit: the factor, and the range's ends
    CHECK(Timestep::longer(10.0, std::nullopt) == 10.0 * TIMESTEP_CHANGE_FACTOR);
    CHECK(Timestep::shorter(10.0) == 10.0 / TIMESTEP_CHANGE_FACTOR);
    CHECK(Timestep::longer(TIMESTEP_RANGE.second / 1.01, std::nullopt) == TIMESTEP_RANGE.second);
    CHECK(Timestep::longer(TIMESTEP_RANGE.second, std::nullopt) == TIMESTEP_RANGE.second);
    CHECK(Timestep::shorter(TIMESTEP_RANGE.first * 1.01) == TIMESTEP_RANGE.first);
    CHECK(Timestep::shorter(TIMESTEP_RANGE.first) == TIMESTEP_RANGE.first);

    // A scenario's largest timestep stops it: reached exactly, then kept
    const std::optional<double> max_s = 91.92;
    CHECK(Timestep::longer(10.0, max_s) == 10.0 * TIMESTEP_CHANGE_FACTOR);
    CHECK(Timestep::longer(90.0, max_s) == 91.92);
    CHECK(Timestep::longer(91.92, max_s) == 91.92);
    double timestep = 9.51;
    int presses = 0;
    while (Timestep::longer(timestep, max_s) != timestep) {
        const double longer = Timestep::longer(timestep, max_s);
        CHECK(longer > timestep && longer <= *max_s);
        timestep = longer;
        presses++;
    }
    CHECK(timestep == *max_s && presses == 24);  // 9.51 * 1.1^23 = 85.2
    // Back down and up again, to the same limit
    timestep = Timestep::shorter(Timestep::shorter(timestep));
    CHECK_NEAR(timestep, 91.92 / TIMESTEP_CHANGE_FACTOR / TIMESTEP_CHANGE_FACTOR, 1e-12);
    timestep = Timestep::longer(Timestep::longer(Timestep::longer(timestep, max_s), max_s), max_s);
    CHECK(timestep == *max_s);

    // A timestep already beyond the scenario's stays, and can come back down
    CHECK(Timestep::longer(200.0, max_s) == 200.0);
    CHECK(Timestep::shorter(200.0) == 200.0 / TIMESTEP_CHANGE_FACTOR);
    // A scenario's limit beyond the range doesn't extend it
    CHECK(Timestep::longer(TIMESTEP_RANGE.second, 2.0 * TIMESTEP_RANGE.second)
            == TIMESTEP_RANGE.second);
}
}  // namespace

int main() {
    test_timestep();
    return Check::result();
}
