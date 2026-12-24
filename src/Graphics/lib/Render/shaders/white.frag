// The auto white point, into a 1x1 target, followed in log space, with the log2 that the next
// histogram's bins start at, centred on it. A single fragment reads every bin, eight at a time and
// then four, so that their fetches overlap. With DISCS, it goes `disc_share` of the way (in log
// space) up to the white point of the light on discs, the histogram's second channel
// (ToneMath::white_with_discs()): a surface big enough to show its shading isn't overexposed for
// the sake of the points around it, which outnumber its blocks.

uniform sampler2D histogram;
uniform float quantile;
uniform float adapt;          // 1 - exp(-frame time / adapt time)
uniform bool snap;            // first frame, resize
uniform float rescale;        // the previous white point's into this frame's light: the gain's
                              // change (HdrRenderer::Frame::exposure_gain)
#ifdef DISCS
uniform float disc_share;     // HdrRenderer::Frame::disc_white_share
#endif

float bin(int i, int channel) {
    return texelFetch(histogram, ivec2(i, 0), 0)[channel];
}

// Whether the white point is in bin i, of `count` blocks, searching from the top: the value with
// `target` blocks above it, interpolated in the bin in log2; else the blocks above take its count
bool white_in(int i, float count, float target, float log2_min, inout float above,
        inout float white) {
    if (count > 0.0 && above + count > target) {
        white = exp2(log2_min + (float(i) + 1.0 - (target - above) / count) / BINS_PER_OCTAVE);
        return true;
    }
    above += count;
    return false;
}

// The white point of a channel of the histogram: the value with (1 - quantile) of its blocks
// above it, interpolated in its bin in log2
float measured(float total, int channel) {
    float log2_min = histogram_log2_min();
    float target = (1.0 - quantile) * total;
    float above = 0.0;
    float white = AUTO_WHITE_SMALLEST;
    for (int i = HISTOGRAM_BINS - 4; i >= 0; i -= 4) {
        vec4 counts = vec4(bin(i, channel), bin(i + 1, channel), bin(i + 2, channel),
                bin(i + 3, channel));
        if (white_in(i + 3, counts.w, target, log2_min, above, white)
                || white_in(i + 2, counts.z, target, log2_min, above, white)
                || white_in(i + 1, counts.y, target, log2_min, above, white)
                || white_in(i, counts.x, target, log2_min, above, white)) {
            break;
        }
    }
    return max(white, AUTO_WHITE_SMALLEST);
}

float total(int channel) {
    float sum = 0.0;
    for (int i = 0; i < HISTOGRAM_BINS; i += 8) {
        sum += bin(i, channel) + bin(i + 1, channel) + bin(i + 2, channel) + bin(i + 3, channel)
               + bin(i + 4, channel) + bin(i + 5, channel) + bin(i + 6, channel)
               + bin(i + 7, channel);
    }
    return sum;
}

void main() {
    float blocks = total(0);
    float old = texelFetch(previous, ivec2(0, 0), 0).r * rescale;
    float w = old > 0.0 ? old : 1.0;  // nothing visible: the white point stays, at first a body's
    if (blocks > 0.0) {
        float white = measured(blocks, 0);
#ifdef DISCS
        float disc_blocks = total(1);
        if (disc_blocks > 0.0) {
            white *= pow(max(measured(disc_blocks, 1) / white, 1.0), disc_share);
        }
#endif
        w = snap || !(old > 0.0) ? white : exp2(mix(log2(old), log2(white), adapt));
    }
    gl_FragColor = vec4(w, floor(log2(w)) - float(HISTOGRAM_BINS) / BINS_PER_OCTAVE / 2.0, 0.0,
            0.0);
}
