// A block's point, counted in its bin (see histogram.vert): with DISCS, in the histogram's second
// channel

void main() {
#ifdef DISCS
    gl_FragColor = vec4(0.0, 1.0, 0.0, 0.0);
#else
    gl_FragColor = vec4(1.0, 0.0, 0.0, 0.0);
#endif
}
