#pragma once

#include <optional>
#include <span>
#include <vector>

#include "SFML/System/Vector2.hpp"
#include "SFML/System/Vector3.hpp"


// The renderer's tone curve, trails and auto exposure as its shaders compute them (in shaders/:
// tonemap.frag, trail.frag, segment.frag, reduce.frag, histogram_window.glsl and white.frag), on
// the CPU. Light is linear RGB; its luminance counts bodies per pixel.
namespace ToneMath {
// The display level of luminance `intensity`: asinh(I / beta) / asinh(white / beta), which is 1
// at the white point and goes on above it
float level(float intensity, float white, float beta);
// The curve's softening as the shaders get it, divided by the stretch: TONE_SOFTENING in absolute
// terms (in a frame's light, over its exposure gain: Cue.hpp) and TONE_SOFTENING_SHARE of the
// white point, the smaller of which they take (beta())
sf::Vector2f softening(float stretch, double exposure_gain = 1.0);
float beta(sf::Vector2f softening, float white);

// A trail pixel: the light it was given last, that light's age (seconds), and whether it showed
// the selection
struct TrailPixel {
    sf::Vector3f light;
    float age = 0.f;
    bool selected = false;

    bool operator==(const TrailPixel&) const = default;
};
// Its display level: its light's, up to 1 (the selection's: 1), times 1 - age / fade_time, and 0
// from the fade time on
float trail_level(const TrailPixel& pixel, float fade_time, float white, float beta);
// The light that shows a trail pixel's light of `age` as the tonemap does: in its hue, at the
// pixel's display level (the selection aside), which world trails are drawn as
sf::Vector3f trail_light(sf::Vector3f light, float age, float fade_time, float white, float beta);
// The pixel after a frame of `frame_time` (0 paused) that gave it `light`, `selection_coverage`
// of it covered by the selection: the light takes the pixel if it is shown at least as bright, or
// if it holds TRAIL_TAKEOVER_MIN of a body's light (luminance) of another colour (hue off by more
// than TRAIL_HUE_TOLERANCE) and that body would be, laid over another colour as far as it covers
// the pixel (a body's light covers it); else the pixel ages, and is black once its level reaches 0
TrailPixel trail_step(const TrailPixel& pixel, sf::Vector3f light, float selection_coverage,
        float frame_time, float fade_time, float white, float beta);
// A block's light for the white point, from its brightest window of 2x2 pixels: that window's mean
// luminance `window`, counted as what one pixel would hold of it: once for a smooth field, 4 times
// for a body alone, whose splat's 2x2 pixels hold all of its light wherever it is on them, and
// between by how alone it is (the square of how far the window's mean is from 1 to 4 times the
// mean `around` of the 4x4 pixels around it). A disc is a surface, whose light is what each of its
// pixels holds: where discs cover `covered` of the window's 4 pixels, 4 / `covered` times at most,
// which goes from a surface's to a body's as a disc shrinks to a splat.
float block_light(float window, float around, float covered = 0.f);
// How far the white point goes from that of all the light towards that of the light on discs, by
// the largest disc's radius on screen: 0 up to DISC_WHITE_RADII_PX.first, 1 from .second, smoothly
// in the radius' logarithm between
float disc_white_share(double radius_px);
// The white point `share` of the way, in log space, from `white` up to `disc_white`, that of the
// light on discs, where that is the higher
float white_with_discs(float white, float disc_white, float share);
// The log2 that the bins of the white point's histogram start at when centred on `white` (> 0):
// half their octaves below its octave, a whole number, so that the bins' edges stay as it moves
float histogram_log2_min(float white);
// The auto white point from a histogram of the blocks' light in log2 bins, bin i starting at
// 2^(log2_min + i / bins_per_octave): the value with (1 - quantile) of the blocks above it,
// interpolated in its bin in log2, at least `min_white`. Nullopt if the histogram is empty.
std::optional<float> white_from_histogram(std::span<const float> histogram, float quantile,
        float min_white, float log2_min, float bins_per_octave);
// The q-quantile of `values` (reordered, not empty), the value at rank round(q (n - 1))
float quantile(std::vector<float>& values, double q);
// `current` moved towards `target` in log space, as an exponential over `dt` of time constant
// `tau` (both positive)
double smoothed(double current, double target, double dt, double tau);
}  // namespace ToneMath
