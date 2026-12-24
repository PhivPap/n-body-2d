#include "Constants/Constants.hpp"
#include "Render/BodyRadius.hpp"
#include "RenderTest.hpp"


namespace {
// The radii from masses: Chen and Kipping's relation at the Earth's, Jupiter's and the Sun's
// masses (1.008 R_E, 1.255 R_J, 0.960 R_sun), joined at its transitions, rising with the mass but
// for the Jovian worlds; black holes above 300 solar masses at their horizons; nothing massless
void test_body_radius() {
    using namespace BodyRadius;
    constexpr double EARTH = 5.9722e24, JUPITER = 1.89813e27, SUN = SOLAR_MASS_KG;
    CHECK_NEAR(from_mass_m(EARTH) / 6.371e6, 1.008, 1e-3);
    CHECK_NEAR(from_mass_m(JUPITER) / 6.9911e7, 1.2546, 1e-3);
    CHECK_NEAR(from_mass_m(SUN) / 6.957e8, 0.9602, 1e-3);
    for (const double transition : {2.04 * EARTH, 0.414 * JUPITER, 0.08 * SUN}) {
        CHECK_NEAR(from_mass_m(transition * (1.0 + 1e-9)) / from_mass_m(transition), 1.0, 1e-8);
    }
    CHECK(from_mass_m(2.0 * EARTH) > from_mass_m(EARTH)
            && from_mass_m(100.0 * EARTH) > from_mass_m(10.0 * EARTH)
            && from_mass_m(JUPITER) < from_mass_m(0.414 * JUPITER)
            && from_mass_m(10.0 * SUN) > from_mass_m(SUN));
    CHECK(!black_hole(STAR_MASS_MAX_SOLAR * SUN) && black_hole(STAR_MASS_MAX_SOLAR * SUN * 1.01));
    const double hole = 4.3e6 * SUN;
    CHECK_NEAR(from_mass_m(hole),
            2.0 * Constants::Simulation::G * hole
                    / (Constants::Simulation::SPEED_OF_LIGHT * Constants::Simulation::SPEED_OF_LIGHT),
            1.0);
    CHECK(from_mass_m(0.0) == 0.0 && from_mass_m(-1.0) == 0.0);
}
}  // namespace


void Tests::body_radius() {
    RUN(test_body_radius);
}
