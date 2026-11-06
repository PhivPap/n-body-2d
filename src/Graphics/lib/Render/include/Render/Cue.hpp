#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

#include "Camera/Projection.hpp"
#include "Constants/Constants.hpp"


// The depth and size cues: a body's light is scaled by its cue factor
// C = (d_t / max(d, d_min))^k (R / R_ref)^2, d_t the camera's distance from its target and d the
// body's from the eye (perspective only: orthographic has no eye), d_min CUE_MIN_DISTANCE_FRACTION
// of d_t or the body's radius, k the depth cue, and for a body with a radius R the size factor
// against the reference radius R_ref. A body at the target's distance with the reference radius
// (or none) keeps its light, and a near body looks slightly bigger: its splat grows by the depth
// cue's CUE_GROWTH_EXPONENT power, at most CUE_GROWTH_MAX times, its light spread over it. Its
// vertex holds the codes of its squared distance ratio (d / d_t)^2 (depth_code(), floored at its
// radius) and of the size factor's log2 (size_code(), see BodyVertex.hpp), which the renderer's
// shaders decode, with k a uniform and the floor at CUE_MIN_DISTANCE_FRACTION theirs
// (HdrRenderer.cpp): the codes are distances, which also tell what the bodies drawn at their real
// size hide (Disc.hpp; in orthographic, depths behind a plane in front of them). The functions are
// inline for the bodies' vectorized pass. The shaders' arithmetic is mirrored here for the tests.
namespace Cue {
// The squared distance ratio (d / d_t)^2 as a bfloat16, the float's top 16 bits (an 8-bit
// exponent, a 7-bit mantissa: within 0.2% of the distance), which the shaders decode
// arithmetically (GLSL 1.50 has no bit casts) and take the logarithm of; its top bit, a positive
// float's sign, is free (BodyVertex::DISC). DEPTH_NEUTRAL: at the target's distance. The size
// factor's log2 in CUE_SIZE_STEPS_PER_OCTAVE steps, offset by SIZE_NEUTRAL (the reference radius)
// into 7 bits.
constexpr uint16_t DEPTH_NEUTRAL = 0x3f80;
constexpr uint8_t SIZE_NEUTRAL = 64;
constexpr uint8_t SIZE_CODE_MAX = 127;

// The depth code of a positive squared distance ratio (an infinity's is an infinity's, far away),
// rounded: shifts and an addition, which leave a loop vectorized where a logarithm, a libm call,
// wouldn't. In 32 bits for such a loop: with 16-bit values in it, its vectors hold twice as many
// bodies, in twice as many registers (6% slower).
inline uint32_t depth_bits(float ratio_sq) {
    return (std::bit_cast<uint32_t>(ratio_sq) + 0x8000u) >> 16;
}

inline uint16_t depth_code(float ratio_sq) {
    return static_cast<uint16_t>(depth_bits(ratio_sq));
}

// log2(d_t / d) of a depth code, as the shaders decode it: -log2 of the ratio / 2
inline float depth_log2(uint16_t code) {
    const auto exponent = static_cast<float>(code >> 7);
    const auto mantissa = static_cast<float>(code & 0x7f);
    return -0.5f * (exponent - 127.f + std::log2(1.f + mantissa / 128.f));
}

// The code of the size factor's log2, rounded, clamped to 7 bits
inline uint8_t size_code(float size_log2) {
    const float steps = std::round(size_log2 * Constants::Graphics::CUE_SIZE_STEPS_PER_OCTAVE);
    return static_cast<uint8_t>(std::clamp(steps + SIZE_NEUTRAL, 0.f,
            static_cast<float>(SIZE_CODE_MAX)));
}

inline float size_log2(uint8_t code) {
    return (static_cast<float>(code) - static_cast<float>(SIZE_NEUTRAL))
           / Constants::Graphics::CUE_SIZE_STEPS_PER_OCTAVE;
}

// The size factor's log2, 2 log2(R / R_ref)
inline float size_log2(double radius_m, double reference_radius_m) {
    return static_cast<float>(2.0 * std::log2(radius_m / reference_radius_m));
}

// The depth codes of a view, worked out while the depth cue acts (in perspective, k > 0) or
// bodies drawn at their real size hide others: in perspective the squared distance ratio of a
// body `distance_sq` from the eye, in orthographic that of its depth behind `front_m` (camera
// coordinates; 0 in front of it), a plane in front of the discs, whose occlusion alone needs it.
// What isn't a number is far away.
struct Depth {
    double inverse_target = 0.0;     // 1 / d_t
    double inverse_target_sq = 0.0;  // 1 / d_t^2
    double front_m = 0.0;            // orthographic
    bool orthographic = false;
    bool active = false;

    bool operator==(const Depth&) const = default;
    float ratio_sq(double distance_sq) const {
        return static_cast<float>(distance_sq * inverse_target_sq);
    }
    float behind_sq(double depth_m) const {
        const double behind = std::max(depth_m - front_m, 0.0) * inverse_target;
        return static_cast<float>(behind * behind);
    }
    // The code of camera coordinates: in perspective at least `floor_m` from the eye (a body's
    // radius)
    uint16_t code(const Projection::Vec& camera, double floor_m = 0.0) const;
};

inline Depth depth(double target_distance_m, bool active) {
    return {.inverse_target = 1.0 / target_distance_m,
            .inverse_target_sq = 1.0 / (target_distance_m * target_distance_m),
            .active = active};
}

inline Depth orthographic_depth(double target_distance_m, double front_m) {
    Depth depth = Cue::depth(target_distance_m, true);
    depth.front_m = front_m;
    depth.orthographic = true;
    return depth;
}

inline uint16_t Depth::code(const Projection::Vec& camera, double floor_m) const {
    return depth_code(orthographic ? behind_sq(camera.z)
                                   : ratio_sq(std::max(camera.dot(camera), floor_m * floor_m)));
}

// A body with a radius: its size factor's log2 and code, and its radius, which floors its distance
struct SizedBody {
    uint32_t index;
    uint8_t size_code;
    float size_log2;
    double radius_m;
};

// log2(d_t / d_min) at most: d_min at least CUE_MIN_DISTANCE_FRACTION of d_t
inline float depth_log2_max() {
    return -static_cast<float>(std::log2(Constants::Graphics::CUE_MIN_DISTANCE_FRACTION));
}

// The shaders': the depth cue's log2, k log2(d_t / max(d, d_min)), from a code that holds d (or a
// radius that floors it)
inline float depth_cue_log2(uint16_t depth, float k) {
    return k * std::min(depth_log2(depth), depth_log2_max());
}

// The shaders': the cue factor's log2, the depth cue's plus the size's
inline float log2_factor(uint16_t depth, uint8_t size, float k) {
    return depth_cue_log2(depth, k) + size_log2(size);
}

// The shaders': a splat's growth with the depth cue (`k_log2_ratio`, k log2(d_t / max(d, d_min))):
// its CUE_GROWTH_EXPONENT power, from 1 to CUE_GROWTH_MAX
inline float growth(float k_log2_ratio) {
    using namespace Constants::Graphics;
    return std::clamp(std::exp2(k_log2_ratio * CUE_GROWTH_EXPONENT), 1.f, CUE_GROWTH_MAX);
}

// The shaders': the sum along an axis of a tent splat's weights max(0, 1 - |x| / h) over the
// pixel centres, `offset` (in [0, 1)) past the nearest one before the body; 1 at h = 1
inline float tent_sum(float half_width, float offset) {
    const float before = std::ceil(half_width - offset);       // centres at offset, offset + 1, ...
    const float after = std::ceil(half_width + offset) - 1.f;  // at 1 - offset, 2 - offset, ...
    return before + after
           - (before * offset + 0.5f * before * (before - 1.f) + 0.5f * after * (after + 1.f)
                     - after * offset)
                     / half_width;
}

// The shaders': what a disc's light per pixel is multiplied by when its radius grows from `radius`
// to `grown` pixels, so that its light stays the same: their anti-aliased areas' ratio
inline float disc_scale(float radius, float grown) {
    return (radius * radius + 1.f / 12.f) / (grown * grown + 1.f / 12.f);
}
}  // namespace Cue
