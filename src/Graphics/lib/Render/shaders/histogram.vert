// One point per block, added into the bin of its light's log2, of HISTOGRAM_BINS from
// 2^histogram_log2_min(): light beyond them counts in the first or the last, which the white point
// then moves towards. With DISCS, the blocks' light on discs instead, counted in the histogram's
// second channel.

uniform sampler2D blocks;
uniform ivec2 blocks_size;

void main() {
    ivec2 p = ivec2(gl_VertexID % blocks_size.x, gl_VertexID / blocks_size.x);
#ifdef DISCS
    float m = texelFetch(blocks, p, 0).g;
#else
    float m = texelFetch(blocks, p, 0).r;
#endif
    gl_PointSize = 1.0;
    if (!(m > 0.0)) {  // empty (or NaN): not counted
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    float bin = clamp(floor((log2(m) - histogram_log2_min()) * BINS_PER_OCTAVE), 0.0,
            float(HISTOGRAM_BINS - 1));
    gl_Position = vec4((bin + 0.5) / float(HISTOGRAM_BINS) * 2.0 - 1.0, 0.0, 0.0, 1.0);
}
