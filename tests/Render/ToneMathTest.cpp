#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <random>
#include <vector>

#include "Constants/Constants.hpp"
#include "Render/Colors.hpp"
#include "Render/ToneMath.hpp"
#include "RenderTest.hpp"


namespace {
void test_tone_curve() {
    using ToneMath::level;
    const float white = 37.f, beta = 2.f;
    CHECK_NEAR(level(white, white, beta), 1.0, 1e-6);
    CHECK(level(0.f, white, beta) == 0.f);
    bool monotonic = true;
    for (float intensity = 0.01f; intensity < 1e4f; intensity *= 1.1f) {
        monotonic &= level(intensity * 1.1f, white, beta) > level(intensity, white, beta);
    }
    CHECK(monotonic);
    CHECK(level(2.f * white, white, beta) > 1.f);
}

// A trail pixel fades to black in the fade time, whatever its brightness, linearly in display
// level; light takes it if shown at least as bright, or if it holds half a body that is, so that
// a newer trail replaces an older one; the selection's light takes it at full brightness
void test_trails() {
    using ToneMath::TrailPixel, ToneMath::trail_level, ToneMath::trail_step;
    const float white = 40.f, beta = 2.f, fade = 10.f;
    const sf::Vector3f color = Colors::unit_luminance({1.f, 0.5f, 0.2f});
    for (const float intensity : {40.f, 1.f}) {
        TrailPixel pixel = trail_step({}, intensity * color, 0.f, 0.01f, fade, white, beta);
        TrailPixel expected{intensity * color, 0.f, false};
        CHECK(pixel == expected);
        const float start = trail_level(pixel, fade, white, beta);
        for (int k = 0; k < 3; k++) {
            pixel = trail_step(pixel, {}, 0.f, 1.f, fade, white, beta);
        }
        expected.age = 3.f;
        CHECK(pixel == expected);
        CHECK_NEAR(trail_level(pixel, fade, white, beta), 0.7f * start, 1e-6);
        pixel = trail_step(pixel, {}, 0.f, 6.5f, fade, white, beta);
        CHECK(trail_level(pixel, fade, white, beta) > 0.f);
        CHECK(trail_step(pixel, {}, 0.f, 0.5f, fade, white, beta) == TrailPixel{});
    }
    const TrailPixel lit{color, 2.f, false};
    CHECK(trail_step(lit, {}, 0.f, 0.f, fade, white, beta) == lit);  // paused
    // A body's light at 0.9 of its level, then: over half of a body of another colour takes it,
    // under half doesn't, and neither does the same colour (a trail overlapping itself in a bend)
    const TrailPixel old{color, 0.f, false};
    const sf::Vector3f blue = Colors::unit_luminance({0.2f, 0.4f, 1.f});
    // ...over the old light as it shows now, as far as it leaves it uncovered
    const float now = beta * std::sinh(0.9f * ToneMath::level(1.f, white, beta)
                                       * std::asinh(white / beta));
    const TrailPixel taken = trail_step(old, 0.6f * blue, 0.f, 1.f, fade, white, beta);
    const TrailPixel kept{color, 1.f, false};
    const sf::Vector3f off = taken.light - (0.6f * blue + 0.4f * now * color);
    CHECK(taken.age == 0.f && !taken.selected
            && std::max({std::abs(off.x), std::abs(off.y), std::abs(off.z)}) < 1e-5f);
    CHECK(trail_step(old, 0.4f * blue, 0.f, 1.f, fade, white, beta) == kept);
    CHECK(trail_step(old, 0.6f * color, 0.f, 1.f, fade, white, beta) == kept);
    // The selection, a quarter of a pixel of it: full brightness, until brighter light comes
    const sf::Vector3f select = 0.25f * color;
    const TrailPixel selected = trail_step(old, select, 0.25f, 1.f, fade, white, beta);
    const TrailPixel expected_selected{select, 0.f, true};
    CHECK(selected == expected_selected);
    CHECK_NEAR(trail_level(trail_step(selected, {}, 0.f, 1.f, fade, white, beta), fade, white,
                       beta),
            0.9, 1e-6);
    CHECK(trail_step(selected, 30.f * color, 0.f, 1.f, fade, white, beta).light == 30.f * color);
    CHECK(trail_step(selected, 20.f * color, 0.f, 1.f, fade, white, beta).selected);
    // As the tonemap shows a trail pixel: its light in its hue at the pixel's level, light above
    // the white point at the white point, nothing from the fade time on
    for (const float intensity : {3.f, 100.f}) {
        for (const float age : {0.f, 2.5f, 9.f}) {
            const sf::Vector3f shown =
                    ToneMath::trail_light(intensity * color, age, fade, white, beta);
            CHECK_NEAR(ToneMath::level(Colors::luminance(shown), white, beta),
                    trail_level({intensity * color, age, false}, fade, white, beta), 1e-5);
            CHECK_NEAR(shown.x / shown.z, color.x / color.z, 1e-5);
        }
    }
    CHECK_NEAR(Colors::luminance(ToneMath::trail_light(3.f * color, 0.f, fade, white, beta)), 3.f,
            1e-5);
    CHECK_NEAR(Colors::luminance(ToneMath::trail_light(100.f * color, 0.f, fade, white, beta)),
            white, 1e-3);
    CHECK(ToneMath::trail_light(3.f * color, fade, fade, white, beta) == sf::Vector3f());
    CHECK(ToneMath::trail_light({}, 0.f, fade, white, beta) == sf::Vector3f());
}

void test_white_from_histogram() {
    using namespace Constants::Graphics;
    // The bins centred on a white point: from half their octaves below its octave, whole
    // octaves, so the same for every white point of an octave and an octave on for the next
    const float half_octaves = EXPOSURE_HISTOGRAM_BINS / EXPOSURE_BINS_PER_OCTAVE / 2.f;
    CHECK(ToneMath::histogram_log2_min(1.f) == -half_octaves
            && ToneMath::histogram_log2_min(1.99f) == -half_octaves
            && ToneMath::histogram_log2_min(2.f) == 1.f - half_octaves
            && ToneMath::histogram_log2_min(0.99f) == -1.f - half_octaves
            && ToneMath::histogram_log2_min(std::exp2(-80.3f)) == -81.f - half_octaves
            && ToneMath::histogram_log2_min(AUTO_WHITE_SMALLEST) == -100.f - half_octaves);
    const float log2_min = ToneMath::histogram_log2_min(1.f);
    const auto white = [&](const std::vector<float>& histogram,
                               float quantile = AUTO_WHITE_QUANTILE, float min_white = 0.f) {
        return ToneMath::white_from_histogram(histogram, quantile, min_white, log2_min,
                EXPOSURE_BINS_PER_OCTAVE);
    };
    const auto bin_value = [&](float bin) {  // where a bin, or a point in it, starts
        return std::exp2(log2_min + bin / EXPOSURE_BINS_PER_OCTAVE);
    };
    std::vector<float> histogram(EXPOSURE_HISTOGRAM_BINS, 0.f);
    CHECK(!white(histogram));
    // A single bin: near its top, 0.1% of its blocks above
    histogram[40] = 100.f;
    CHECK_NEAR(*white(histogram), bin_value(41.f - 0.001f), 1e-5);
    // Uniform
    std::fill(histogram.begin(), histogram.end(), 1.f);
    constexpr auto bins = static_cast<float>(EXPOSURE_HISTOGRAM_BINS);
    CHECK_NEAR(*white(histogram) / bin_value(bins - (1.f - AUTO_WHITE_QUANTILE) * bins), 1.0, 1e-5);
    // Right at a bin edge (exactly, in floats): the top of the bin below it
    std::fill(histogram.begin(), histogram.end(), 0.f);
    histogram[10] = 3.f;
    histogram[50] = 1.f;
    CHECK_NEAR(*white(histogram, 0.75f), bin_value(11.f), 1e-6);
    // The floor
    std::fill(histogram.begin(), histogram.end(), 0.f);
    histogram[0] = 5.f;
    CHECK(*white(histogram, AUTO_WHITE_QUANTILE, 1.f) == 1.f);
    CHECK(*white(histogram) < 1.f);
}

// What the white point is measured from: a block's brightest window as one pixel would hold it,
// and how far the discs' own light takes it
void test_white_point_light() {
    using namespace Constants::Graphics;
    // A smooth field counts what its window holds, whatever brighter lies around it; a body
    // alone, all of its light: four times its window's mean
    CHECK(ToneMath::block_light(3.f, 3.f) == 3.f && ToneMath::block_light(3.f, 50.f) == 3.f);
    CHECK(ToneMath::block_light(0.25f, 0.0625f) == 1.f
            && ToneMath::block_light(0.25f, 0.01f) == 1.f
            && ToneMath::block_light(1e-30f, 2.5e-31f) == 4e-30f);
    CHECK(ToneMath::block_light(0.f, 0.f) == 0.f);
    // Between, by the square of how alone it is: a field's straight edge (a row of the 4x4 pixels
    // around it empty: 4/3 of their mean) 3.7% more than its window holds, a row of bodies (twice
    // the mean around) a third more, where in proportion they would count a third and twice more
    CHECK_NEAR(ToneMath::block_light(1.f, 0.75f), 1.0 + 3.0 / 81.0, 1e-6);
    CHECK_NEAR(ToneMath::block_light(1.f, 0.5f), 4.0 / 3.0, 1e-6);
    CHECK_NEAR(ToneMath::block_light(1.f, 0.4f), 1.75, 1e-6);
    // Where discs cover it, at most as much as each covered pixel would hold of it: a window
    // wholly on one what it holds, one with half of it on a small one twice that, and one with a
    // pixel's worth or less, a splat's, all of its light, as a body's
    CHECK(ToneMath::block_light(1.f, 0.25f, 4.f) == 1.f
            && ToneMath::block_light(0.5f, 0.125f, 2.f) == 1.f
            && ToneMath::block_light(0.25f, 0.0625f, 1.f) == 1.f
            && ToneMath::block_light(0.25f, 0.0625f, 0.01f) == 1.f);
    // ...and a limb across a field as bright, what the field's do
    CHECK(ToneMath::block_light(1.f, 1.f, 1.f) == 1.f);

    // The discs' own white point counts from the largest disc's radius: not at all up to the
    // first, wholly from the second, halfway at their geometric mean, never less for a larger
    const double first = DISC_WHITE_RADII_PX.first, second = DISC_WHITE_RADII_PX.second;
    CHECK(ToneMath::disc_white_share(0.0) == 0.f && ToneMath::disc_white_share(0.5 * first) == 0.f
            && ToneMath::disc_white_share(first) == 0.f
            && ToneMath::disc_white_share(second) == 1.f
            && ToneMath::disc_white_share(1e9) == 1.f
            && ToneMath::disc_white_share(std::numeric_limits<double>::infinity()) == 1.f
            && ToneMath::disc_white_share(std::numeric_limits<double>::quiet_NaN()) == 0.f);
    CHECK_NEAR(ToneMath::disc_white_share(std::sqrt(first * second)), 0.5, 1e-6);
    // Smoothly: a quarter of the way in the log, 0.15625 (3 t^2 - 2 t^3)
    CHECK_NEAR(ToneMath::disc_white_share(first * std::pow(second / first, 0.25)), 0.15625, 1e-6);
    bool rising = true;
    for (double r = first; r < second; r *= 1.01) {
        rising &= ToneMath::disc_white_share(1.01 * r) > ToneMath::disc_white_share(r);
    }
    CHECK(rising);
    // The white point that share of the way up to the discs', in log space; never down
    CHECK(ToneMath::white_with_discs(2.f, 32.f, 0.f) == 2.f
            && ToneMath::white_with_discs(2.f, 1.f, 1.f) == 2.f);
    CHECK_NEAR(ToneMath::white_with_discs(2.f, 32.f, 1.f), 32.0, 1e-4);
    CHECK_NEAR(ToneMath::white_with_discs(2.f, 32.f, 0.5f), 8.0, 1e-5);
    CHECK_NEAR(ToneMath::white_with_discs(1e-20f, 1e-8f, 0.25f), 1e-17, 1e-22);
}

void test_quantile_and_smoothing() {
    std::vector<float> values(100);
    std::iota(values.begin(), values.end(), 1.f);
    std::shuffle(values.begin(), values.end(), std::mt19937(7));
    CHECK(ToneMath::quantile(values, 0.95) == 95.f);
    CHECK(ToneMath::quantile(values, 0.0) == 1.f && ToneMath::quantile(values, 1.0) == 100.f);
    std::vector<float> one = {3.f};
    CHECK(ToneMath::quantile(one, 0.95) == 3.f);
    // Halfway in log space after ln 2 time constants, and nearly there after many
    CHECK_NEAR(ToneMath::smoothed(1.0, 4.0, std::log(2.0), 1.0), 2.0, 1e-12);
    CHECK_NEAR(ToneMath::smoothed(1.0, 4.0, 100.0, 1.0), 4.0, 1e-9);
    CHECK_NEAR(ToneMath::smoothed(5.0, 5.0, 0.5, 1.0), 5.0, 1e-12);
}
}  // namespace


void Tests::tone_math() {
    RUN(test_tone_curve);
    RUN(test_trails);
    RUN(test_white_from_histogram);
    RUN(test_white_point_light);
    RUN(test_quantile_and_smoothing);
}
