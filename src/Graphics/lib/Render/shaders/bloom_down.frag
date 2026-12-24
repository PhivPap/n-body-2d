// The next smaller level: Jimenez's 13 taps ("Next Generation Post Processing in Call of Duty:
// Advanced Warfare", SIGGRAPH 2014), bilinear, which keep a single bright pixel from flickering

uniform sampler2D source;
uniform vec2 texel;        // of the source, in texture coordinates
uniform vec2 target_size;  // pixels

vec3 tap(vec2 uv, float x, float y) {
    return texture2D(source, uv + vec2(x, y) * texel).rgb;
}

void main() {
    vec2 uv = gl_FragCoord.xy / target_size;
    vec3 c = tap(uv, 0.0, 0.0) * 0.125;
    c += (tap(uv, -2.0, -2.0) + tap(uv, 2.0, -2.0) + tap(uv, -2.0, 2.0) + tap(uv, 2.0, 2.0))
         * 0.03125;
    c += (tap(uv, 0.0, -2.0) + tap(uv, -2.0, 0.0) + tap(uv, 2.0, 0.0) + tap(uv, 0.0, 2.0))
         * 0.0625;
    c += (tap(uv, -1.0, -1.0) + tap(uv, 1.0, -1.0) + tap(uv, -1.0, 1.0) + tap(uv, 1.0, 1.0))
         * 0.125;
    gl_FragColor = vec4(c, 0.0);
}
