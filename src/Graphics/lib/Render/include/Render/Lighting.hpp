#pragma once

#include <cstdint>
#include <span>

#include "Camera/Projection.hpp"


// Sunlit: stars light the bodies that aren't stars, which reflect albedo (R_s / r)^2 Phi(alpha) of
// the light they would give glowing (their size factor's), summed over the stars: R_s a star's
// radius, r its distance from the body and Phi the Lambert sphere's phase function at the phase
// angle alpha (star, body, eye; 1 at full phase, 1/pi at half, 0 new). Stars are the named bodies
// of STAR_MASS_MIN_SOLAR to STAR_MASS_MAX_SOLAR (BodyRadius.hpp), at most LIGHTS_MAX of them, the
// biggest; black holes give no light, and in a scenario without a star every body glows (as with
// Camera, the other setting). The renderer shades discs pixel by pixel, 1.5 max(0, n.l) a star,
// whose mean over a disc is Phi; points take the sum in their size codes.
namespace Shadow {
class Frame;
}

namespace Lighting {
using Vec = Projection::Vec;
constexpr uint32_t LIGHTS_MAX = 4;
constexpr uint32_t CHUNK = 256;  // reflected_codes() works through the bodies by so many
// A lit scene's exposure leaves out its stars' light, so that they overexpose: up to this many
constexpr uint32_t UNMETERED_MAX = 8;
constexpr double DEFAULT_ALBEDO = 0.3;  // a body's that the Bodies section gives none

struct Star {
    Vec position;  // world
    double radius_m;
};

// Phi at cos(alpha): (sin alpha + (pi - alpha) cos alpha) / pi
double lambert_phase(double cos_alpha);

// A body's reflected light over its own: albedo sum (R_s / r)^2 Phi(alpha), seen from `eye`
// (world), or in orthographic looking along `forward`; each star's light times its share in
// `visible`, if given (Shadow.hpp)
double reflected(Vec position, std::span<const Star> stars, double albedo,
        const Projection& projection, std::span<const double> visible = {});

// The size codes (Cue::size_code()) of `n` bodies of the size factor 1 (no radius) and the
// albedo, at `positions`, in one pass: Phi from Abramowitz and Stegun's 4.4.45 arc cosine (to
// 7e-5) and log2 from the float's bits, which leave it vectorized; SIZE_DARK where they are unlit.
// With `shadows`, each star's light times what the frame's shadows leave a body of it
// (Shadow::Frame::shares()), chunk by chunk: the chunks they don't reach run the same loop as
// without.
void reflected_codes(const sf::Vector3<double>* positions, uint32_t n, std::span<const Star> stars,
        double albedo, const Projection& projection, uint8_t* codes,
        const Shadow::Frame* shadows = nullptr);
}  // namespace Lighting
