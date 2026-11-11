#include "Render/Lighting.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

#include "Constants/Constants.hpp"
#include "Render/Cue.hpp"
#include "Render/Shadow.hpp"


namespace Lighting {
namespace {
constexpr double PI = std::numbers::pi;

// The arc cosine to 7e-5 rad (Abramowitz and Stegun 4.4.45), branch-free
inline double fast_acos(double x) {
    const double a = std::abs(x);
    const double r = std::sqrt(1.0 - a) * (1.5707288 + a * (-0.2121144 + a * (0.0742610
                                                                         - 0.0187293 * a)));
    return x >= 0.0 ? r : PI - r;
}

inline double phase(double cos_alpha, double alpha) {
    return (std::sqrt(std::max(1.0 - cos_alpha * cos_alpha, 0.0)) + (PI - alpha) * cos_alpha) / PI;
}

// Where the eye is seen from a body: the eye's world position less the body's, or in orthographic
// against the view's axis
struct Eye {
    Vec position;
    Vec direction;  // orthographic: -forward
    bool orthographic;
};

Eye eye_of(const Projection& projection) {
    const bool orthographic = projection.kind == Projection::Kind::ORTHOGRAPHIC;
    return {.position = projection.origin + projection.eye,
            .direction = -projection.forward,
            .orthographic = orthographic};
}

// A star's light at a body, (R / r)^2 Phi(alpha), the arc cosine `acos` (exact or fast)
template <typename Acos>
inline double star_light(Vec position, const Star& star, const Eye& eye, Acos acos) {
    const Vec to_star = star.position - position;
    const Vec to_eye = eye.orthographic ? eye.direction : eye.position - position;
    const double r_sq = to_star.dot(to_star);
    const double cos_alpha = std::clamp(
            to_star.dot(to_eye) / std::sqrt(r_sq * to_eye.dot(to_eye)), -1.0, 1.0);
    return star.radius_m * star.radius_m / r_sq * phase(cos_alpha, acos(cos_alpha));
}
}  // namespace

double lambert_phase(double cos_alpha) {
    return phase(cos_alpha, std::acos(std::clamp(cos_alpha, -1.0, 1.0)));
}

double reflected(Vec position, std::span<const Star> stars, double albedo,
        const Projection& projection, std::span<const double> visible) {
    const Eye eye = eye_of(projection);
    double light = 0.0;
    for (size_t s = 0; s < stars.size(); s++) {
        light += star_light(position, stars[s], eye, [](double c) { return std::acos(c); })
                 * (s < visible.size() ? visible[s] : 1.0);
    }
    return albedo * light;
}

void reflected_codes(const sf::Vector3<double>* positions, uint32_t n, std::span<const Star> stars,
        double albedo, const Projection& projection, uint8_t* codes,
        const Shadow::Frame* shadows) {
    using Constants::Graphics::CUE_SIZE_STEPS_PER_OCTAVE;
    const Eye eye = eye_of(projection);
    double light[CHUNK], share[CHUNK];
    for (uint32_t first = 0; first < n; first += CHUNK) {
        const uint32_t count = std::min(CHUNK, n - first);
        const sf::Vector3<double>* p = positions + first;
        std::fill(light, light + count, 0.0);
        for (uint32_t s = 0; s < stars.size(); s++) {
            const Star& star = stars[s];
            if (shadows && s < shadows->star_count()
                    && shadows->shares(first, count, s, p, share)) {
                for (uint32_t i = 0; i < count; i++) {
                    light[i] += star_light(p[i], star, eye, fast_acos) * share[i];
                }
                continue;
            }
            for (uint32_t i = 0; i < count; i++) {
                light[i] += star_light(p[i], star, eye, fast_acos);
            }
        }
        // log2 of the light from its float's exponent and a quadratic in its mantissa (to 0.005),
        // in half octaves from SIZE_NEUTRAL, clamped from 1; unlit (0, or not a number) dark
        for (uint32_t i = 0; i < count; i++) {
            const auto x = static_cast<float>(albedo * light[i]);
            const uint32_t bits = std::bit_cast<uint32_t>(x);
            const auto exponent = static_cast<float>(static_cast<int>(bits >> 23) - 127);
            const float m = std::bit_cast<float>((bits & 0x007fffffu) | 0x3f800000u);
            const float log2 = exponent + (-0.34484843f * m + 2.02466578f) * m - 1.67487759f;
            const float steps = std::clamp(log2 * CUE_SIZE_STEPS_PER_OCTAVE
                                                   + (static_cast<float>(Cue::SIZE_NEUTRAL) + 0.5f),
                    1.f, static_cast<float>(Cue::SIZE_CODE_MAX));
            codes[first + i] = static_cast<uint8_t>(static_cast<int>(steps) * (x > 0.f));
        }
    }
}
}  // namespace Lighting
