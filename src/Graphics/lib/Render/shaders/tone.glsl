// The tone curve's asinh and its inverse's sinh, which every shader gets. GLSL's lose everything
// to cancellation at small arguments (NVIDIA's asinh is 0 below about 1e-7): a white point that
// far below the curve's softening, as a disc's surface near the eye has, made the curve 0 / 0,
// whose NaN min() took as 1, saturating every pixel with a trace of light (bloom's coarse levels
// in 32-px blocks). Below 1e-2 their series' first two terms, within 1e-9 of them.

float tone_asinh(float x) {
    return abs(x) < 1e-2 ? x * (1.0 - x * x / 6.0) : asinh(x);
}

float tone_sinh(float x) {
    return abs(x) < 1e-2 ? x * (1.0 + x * x / 6.0) : sinh(x);
}
