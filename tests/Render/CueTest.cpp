#include <algorithm>
#include <cmath>
#include <limits>
#include <random>

#include "Constants/Constants.hpp"
#include "Render/Cue.hpp"
#include "RenderTest.hpp"


namespace {
// The cues' law and their codes: the codes' precision and clamps, the depth codes of both
// projections, the depth cue's floor, the size factor, and the shaders' factor, growth and light
// spread over a grown splat
void test_cue() {
    using namespace Constants::Graphics;
    // Depth codes: the squared distance ratio to 2^-8 (its log2 to 0.003 / 2), exact at powers of
    // 2, the neutral one at the target's distance, an infinity's far away
    std::mt19937 random(11);
    std::uniform_real_distribution<float> log2_ratio_sq(-14.f, 60.f);
    float code_error = 0.f;
    for (int k = 0; k < 10000; k++) {
        const float x = log2_ratio_sq(random);
        code_error = std::max(code_error,
                std::abs(Cue::depth_log2(Cue::depth_code(std::exp2(x))) + 0.5f * x));
    }
    CHECK(code_error <= 0.5f * std::log2(1.f + 1.f / 256.f) + 1e-5f && code_error > 1e-3f);
    bool powers = true;
    for (int e = -14; e <= 60; e++) {
        powers &= Cue::depth_log2(Cue::depth_code(std::ldexp(1.f, e))) == -0.5f * e;
    }
    CHECK(powers);
    CHECK(Cue::depth_code(1.f) == Cue::DEPTH_NEUTRAL && Cue::depth_log2(Cue::DEPTH_NEUTRAL) == 0.f);
    CHECK(Cue::depth_log2(Cue::depth_code(std::numeric_limits<float>::infinity())) <= -64.f);
    // Size codes: to half a step, clamped to 7 bits
    CHECK(Cue::size_code(0.f) == Cue::SIZE_NEUTRAL && Cue::size_log2(Cue::SIZE_NEUTRAL) == 0.f);
    CHECK(Cue::size_log2(Cue::size_code(13.3f)) == 13.5f
            && Cue::size_log2(Cue::size_code(-7.6f)) == -7.5f);
    CHECK(Cue::size_code(100.f) == Cue::SIZE_CODE_MAX && Cue::size_code(-100.f) == 1);
    // A dark body's: no light at all
    constexpr float INF = std::numeric_limits<float>::infinity();
    CHECK(Cue::size_code(-INF) == Cue::SIZE_DARK && Cue::size_log2(Cue::SIZE_DARK) == -INF
            && std::exp2(Cue::log2_factor(Cue::DEPTH_NEUTRAL, Cue::SIZE_DARK, 2.f)) == 0.f);
    CHECK(Cue::size_log2(2e6, 1e6) == 2.f && Cue::size_log2(1e6, 1e6) == 0.f);
    // Depth codes in perspective: the squared distance ratio, whatever the distance (a distance
    // that isn't a number far away); at least a body's radius away
    const Cue::Depth depth = Cue::depth(10.0, true);
    CHECK(depth.active && !Cue::depth(10.0, false).active && !depth.orthographic);
    CHECK(depth.ratio_sq(100.0) == 1.f && depth.ratio_sq(400.0) == 4.f
            && depth.ratio_sq(25.0) == 0.25f && depth.ratio_sq(0.0) == 0.f
            && depth.ratio_sq(1e-6) == 1e-8f);
    CHECK(Cue::depth_log2(Cue::depth_code(depth.ratio_sq(std::numeric_limits<double>::quiet_NaN())))
            < -60.f);
    CHECK(depth.ratio_sq(1e300) == std::numeric_limits<float>::infinity());
    CHECK(depth.code({0.0, 0.0, 1.0}, 2.0) == Cue::depth_code(depth.ratio_sq(4.0))
            && depth.code({0.0, 3.0, 0.0}, 2.0) == Cue::depth_code(depth.ratio_sq(9.0))
            && depth.code({3.0, 0.0, 4.0}) == Cue::depth_code(depth.ratio_sq(25.0)));
    // In orthographic: the depth behind the front plane, 0 in front of it, whatever the distance
    // from the view's axis
    const Cue::Depth ortho = Cue::orthographic_depth(10.0, -5.0);
    CHECK(ortho.active && ortho.orthographic);
    CHECK(ortho.behind_sq(15.0) == 4.f && ortho.behind_sq(-5.0) == 0.f
            && ortho.behind_sq(-50.0) == 0.f && ortho.behind_sq(0.0) == 0.25f);
    CHECK(ortho.code({1e6, -1e6, 15.0}, 1e9) == Cue::depth_code(4.f)
            && ortho.code({0.0, 0.0, -7.0}) == Cue::depth_code(0.f));
    // The factor: k times the depth's log2 plus the size's, the depth cue's at most at
    // CUE_MIN_DISTANCE_FRACTION of d_t
    CHECK(Cue::log2_factor(Cue::depth_code(8.f), Cue::size_code(3.f), 2.f) == 0.f);
    CHECK(Cue::log2_factor(Cue::DEPTH_NEUTRAL, Cue::SIZE_NEUTRAL, 3.f) == 0.f
            && Cue::log2_factor(Cue::depth_code(0.25f), Cue::size_code(-2.f), 0.f) == -2.f);
    const float floor_log2 = -static_cast<float>(std::log2(CUE_MIN_DISTANCE_FRACTION));
    CHECK(Cue::depth_log2_max() == floor_log2
            && Cue::depth_cue_log2(Cue::depth_code(1e-9f), 2.f) == 2.f * floor_log2
            && Cue::depth_cue_log2(Cue::depth_code(0.f), 0.5f) == 0.5f * floor_log2
            && Cue::depth_cue_log2(Cue::depth_code(1.f / 64.f), 1.f) == 3.f
            && Cue::depth_cue_log2(Cue::depth_code(1e-9f), 0.f) == 0.f);
    // The floor is the near plane's distance: a body in view is at its own distance's light,
    // whatever the camera's distance (a hundredth of it away: 2^13.3 times a body's at d_t)
    CHECK(CUE_MIN_DISTANCE_FRACTION == CAMERA_NEAR_FRACTION);
    CHECK_NEAR(Cue::depth_cue_log2(Cue::depth_code(1e-4f), 2.f), std::log2(1e4), 0.01);

    // The distance the light is relative to: the camera's, within LIGHT_DISTANCE_FACTOR_MAX of
    // the starting one either way, so that the gain stays a float over the camera's whole range
    CHECK(Cue::light_distance(3e11, 1.6e12) == 3e11 && Cue::light_distance(1.6e12, 1.6e12) == 1.6e12
            && Cue::light_distance(1.6e12 * LIGHT_DISTANCE_FACTOR_MAX, 1.6e12)
                       == 1.6e12 * LIGHT_DISTANCE_FACTOR_MAX);
    CHECK(Cue::light_distance(CAMERA_DISTANCE_RANGE.first, 1.6e12)
            == 1.6e12 / LIGHT_DISTANCE_FACTOR_MAX);
    CHECK(Cue::light_distance(CAMERA_DISTANCE_RANGE.second, 1.6e12)
            == 1.6e12 * LIGHT_DISTANCE_FACTOR_MAX);
    for (const double start_m : {CAMERA_DISTANCE_RANGE.first, 1.6e12, CAMERA_DISTANCE_RANGE.second}) {
        for (const double distance_m : {CAMERA_DISTANCE_RANGE.first, CAMERA_DISTANCE_RANGE.second}) {
            const double ratio = start_m / Cue::light_distance(distance_m, start_m);
            const auto gain = static_cast<float>(ratio * ratio);
            CHECK(std::isnormal(gain) && std::isnormal(TONE_SOFTENING / gain / 256.f));
        }
    }
}
}  // namespace


void Tests::cue() {
    RUN(test_cue);
}
