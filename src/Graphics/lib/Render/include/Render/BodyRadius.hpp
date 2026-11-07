#pragma once


// The radius the graphics give a named body that the Bodies section gives none, from its mass
// alone: above STAR_MASS_MAX_SOLAR (no star is that heavy) a black hole, its horizon's 2 G M / c^2
// and no light; below, the mean of Chen and Kipping's (2017, ApJ 834, 17) probabilistic
// mass-radius relation, four power laws joined at their transitions: Terran worlds
// R = 1.008 R_E (M / M_E)^0.279 up to 2.04 M_E, Neptunian M^0.589 up to 0.414 Jupiter masses,
// Jovian M^-0.044 up to 0.080 solar masses, then stars M^0.881 (the Earth 1.01 R_E, Jupiter
// 1.25 R_J, the Sun 0.96 R_sun). A particle of a big population stands for many stars or a gas
// parcel, whose mass tells no size: it gets none.
namespace BodyRadius {
constexpr double SOLAR_MASS_KG = 1.98847e30;
constexpr double STAR_MASS_MIN_SOLAR = 0.08;  // the lightest stars: brown dwarves below
constexpr double STAR_MASS_MAX_SOLAR = 300.0;

bool black_hole(double mass_kg);
// The radius (m), 0 for a body without a mass
double from_mass_m(double mass_kg);
}  // namespace BodyRadius
