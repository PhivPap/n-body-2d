// Where the histogram's bins start, for its shader and the white point's alike: where the last
// white point centred them (ToneMath::histogram_log2_min(), which it wrote with itself), shifted
// into this frame's light, or round a body a pixel before there was one

uniform sampler2D previous;   // 1x1: the last white point, and the log2 its bins start at
uniform float shift;          // log2 of the gain's change since (HdrRenderer::Frame::exposure_gain)

float histogram_log2_min() {
    vec2 last = texelFetch(previous, ivec2(0, 0), 0).rg;
    return last.r > 0.0 ? last.g + shift : -float(HISTOGRAM_BINS) / BINS_PER_OCTAVE / 2.0;
}
