#include "Render/BodyRadius.hpp"

#include <cmath>

#include "Constants/Constants.hpp"


namespace BodyRadius {
namespace {
constexpr double EARTH_MASS_KG = 5.9722e24;
constexpr double EARTH_RADIUS_M = 6.371e6;
constexpr double JUPITER_MASS_KG = 1.89813e27;
// Chen and Kipping's (2017) Table 1: the transitions (Earth masses) and the power laws' exponents
constexpr double TERRAN_MAX = 2.04;
constexpr double NEPTUNIAN_MAX = 0.414 * JUPITER_MASS_KG / EARTH_MASS_KG;
constexpr double JOVIAN_MAX = 0.0800 * SOLAR_MASS_KG / EARTH_MASS_KG;
constexpr double TERRAN = 0.279, NEPTUNIAN = 0.589, JOVIAN = -0.044, STELLAR = 0.881;
constexpr double TERRAN_LOG10_RADIUS = 0.00346;  // log10(R / R_E) at an Earth mass
}  // namespace

bool black_hole(double mass_kg) {
    return mass_kg > STAR_MASS_MAX_SOLAR * SOLAR_MASS_KG;
}

double from_mass_m(double mass_kg) {
    using Constants::Simulation::G;
    using Constants::Simulation::SPEED_OF_LIGHT;
    if (!(mass_kg > 0.0)) {
        return 0.0;
    }
    if (black_hole(mass_kg)) {
        return 2.0 * G * mass_kg / (SPEED_OF_LIGHT * SPEED_OF_LIGHT);
    }
    // In Earth masses and radii, each law from where the one below it ends
    const double m = mass_kg / EARTH_MASS_KG;
    double r = std::pow(10.0, TERRAN_LOG10_RADIUS) * std::pow(std::min(m, TERRAN_MAX), TERRAN);
    if (m > TERRAN_MAX) {
        r *= std::pow(std::min(m, NEPTUNIAN_MAX) / TERRAN_MAX, NEPTUNIAN);
    }
    if (m > NEPTUNIAN_MAX) {
        r *= std::pow(std::min(m, JOVIAN_MAX) / NEPTUNIAN_MAX, JOVIAN);
    }
    if (m > JOVIAN_MAX) {
        r *= std::pow(m / JOVIAN_MAX, STELLAR);
    }
    return r * EARTH_RADIUS_M;
}
}  // namespace BodyRadius
