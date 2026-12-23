#include "Render/ToneMath.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>

#include "Constants/Constants.hpp"
#include "Render/Colors.hpp"


namespace ToneMath {
float level(float intensity, float white, float beta) {
    return std::asinh(intensity / beta) / std::asinh(std::max(white, 1e-30f) / beta);
}

sf::Vector2f softening(float stretch, double exposure_gain) {
    using namespace Constants::Graphics;
    return {static_cast<float>(TONE_SOFTENING / exposure_gain) / stretch,
            TONE_SOFTENING_SHARE / stretch};
}

float beta(sf::Vector2f softening, float white) {
    return std::min(softening.x, std::max(white, 1e-30f) * softening.y);
}

float trail_level(const TrailPixel& pixel, float fade_time, float white, float beta) {
    if (!(pixel.age < fade_time)) {
        return 0.f;
    }
    const float shown =
            pixel.selected ? 1.f : std::min(level(Colors::luminance(pixel.light), white, beta), 1.f);
    return shown * (1.f - pixel.age / fade_time);
}

sf::Vector3f trail_light(sf::Vector3f light, float age, float fade_time, float white, float beta) {
    const float intensity = Colors::luminance(light);
    if (!(intensity > 0.f)) {
        return {};
    }
    const float a = std::asinh(std::max(white, 1e-30f) / beta);
    const float shown_level = trail_level({.light = light, .age = age}, fade_time, white, beta);
    return light * (beta * std::sinh(shown_level * a) / intensity);
}

TrailPixel trail_step(const TrailPixel& pixel, sf::Vector3f light, float selection_coverage,
        float frame_time, float fade_time, float white, float beta) {
    using namespace Constants::Graphics;
    TrailPixel aged = pixel;
    aged.age += frame_time;
    const float old_level = trail_level(aged, fade_time, white, beta);
    const float intensity = Colors::luminance(light);
    const bool selected = selection_coverage * SELECT_COVERAGE_GAIN >= 1.f;
    float new_level = selected ? 1.f : std::min(level(intensity, white, beta), 1.f);
    const auto hue = [](sf::Vector3f c) {
        return c / std::max({c.x, c.y, c.z, 1e-30f});
    };
    const sf::Vector3f off = hue(light) - hue(aged.light);
    const bool other =
            std::max({std::abs(off.x), std::abs(off.y), std::abs(off.z)}) > TRAIL_HUE_TOLERANCE;
    if (other && intensity >= TRAIL_TAKEOVER_MIN) {
        new_level =
                std::max(new_level, std::min(level(std::max(intensity, 1.f), white, beta), 1.f));
    }
    if (intensity > 0.f && new_level >= old_level) {
        sf::Vector3f under;  // another colour's light as it shows now, where this one leaves it
        if (other && !aged.selected && old_level > 0.f) {
            const float a = std::asinh(std::max(white, 1e-30f) / beta);
            under = aged.light * (beta * std::sinh(old_level * a) / Colors::luminance(aged.light)
                                         * std::max(0.f, 1.f - intensity));
        }
        return {light + under, 0.f, selected};
    }
    return old_level > 0.f ? aged : TrailPixel{};
}

float block_light(float window, float around, float covered) {
    const float alone = (std::clamp(window / std::max(around, 1e-37f), 1.f, 4.f) - 1.f) / 3.f;
    return window * (1.f + (4.f / std::max(covered, 1.f) - 1.f) * alone * alone);
}

float disc_white_share(double radius_px) {
    using Constants::Graphics::DISC_WHITE_RADII_PX;
    if (!(radius_px > DISC_WHITE_RADII_PX.first)) {
        return 0.f;
    }
    const double t = std::min(std::log(radius_px / DISC_WHITE_RADII_PX.first)
                                      / std::log(DISC_WHITE_RADII_PX.second
                                                 / DISC_WHITE_RADII_PX.first),
            1.0);
    return static_cast<float>(t * t * (3.0 - 2.0 * t));
}

float white_with_discs(float white, float disc_white, float share) {
    return white * std::pow(std::max(disc_white / white, 1.f), share);
}

float histogram_log2_min(float white) {
    using namespace Constants::Graphics;
    return std::floor(std::log2(white))
           - static_cast<float>(EXPOSURE_HISTOGRAM_BINS) / EXPOSURE_BINS_PER_OCTAVE / 2.f;
}

std::optional<float> white_from_histogram(std::span<const float> histogram, float quantile,
        float min_white, float log2_min, float bins_per_octave) {
    float total = 0.f;
    for (const float count : histogram) {
        total += count;
    }
    if (total == 0.f) {
        return std::nullopt;
    }
    const float target = (1.f - quantile) * total;
    float above = 0.f;
    float white = min_white;
    for (size_t i = histogram.size(); i-- > 0;) {
        const float count = histogram[i];
        if (count > 0.f && above + count > target) {
            const float f = (target - above) / count;
            white = std::exp2(log2_min + (static_cast<float>(i) + 1.f - f) / bins_per_octave);
            break;
        }
        above += count;
    }
    return std::max(white, min_white);
}

float quantile(std::vector<float>& values, double q) {
    assert(!values.empty());
    const auto rank = static_cast<size_t>(std::lround(q * static_cast<double>(values.size() - 1)));
    std::nth_element(values.begin(), values.begin() + rank, values.end());
    return values[rank];
}

double smoothed(double current, double target, double dt, double tau) {
    const double adapt = 1.0 - std::exp(-dt / tau);
    return std::exp(std::log(current) + adapt * (std::log(target) - std::log(current)));
}
}  // namespace ToneMath
