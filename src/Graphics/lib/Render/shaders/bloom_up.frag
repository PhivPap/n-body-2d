// A smaller level blurred by a 3x3 tent, added into the next larger one

uniform sampler2D source;
uniform vec2 texel;
uniform vec2 target_size;

vec3 tap(vec2 uv, float x, float y) {
    return texture2D(source, uv + vec2(x, y) * texel).rgb;
}

void main() {
    vec2 uv = gl_FragCoord.xy / target_size;
    vec3 c = tap(uv, 0.0, 0.0) * 4.0;
    c += (tap(uv, 0.0, -1.0) + tap(uv, -1.0, 0.0) + tap(uv, 1.0, 0.0) + tap(uv, 0.0, 1.0)) * 2.0;
    c += tap(uv, -1.0, -1.0) + tap(uv, 1.0, -1.0) + tap(uv, -1.0, 1.0) + tap(uv, 1.0, 1.0);
    gl_FragColor = vec4(c / 16.0, 0.0);
}
