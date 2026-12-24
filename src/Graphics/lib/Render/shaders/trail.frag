// The phosphor, drawn as a sprite of the previous trails: those of the bodies without a radius,
// whose light alone `deposits` holds by then. A pixel holds the light it was given last and that
// light's age (alpha, seconds), or -1 - age where it showed the selection. It is shown at 1 - age /
// fade time of that light's display level (the selection's: 1), so that every trail fades out in
// the fade time. This frame's light takes the pixel if it is shown at least as bright, or if it
// holds TRAIL_TAKEOVER_MIN of a body's light of another colour and that body is shown at least as
// bright: a trail laid over another's replaces it where it half covers pixels, laid over it as far
// as it covers them (a body's light covers a pixel), while a trail overlapping itself keeps its
// brightest light.

uniform sampler2D trails;
uniform sampler2D deposits;   // this frame's light
uniform sampler2D swept;      // this frame's trail segments
uniform sampler2D exposure;   // 1x1: the auto white point
uniform float locked_white;   // > 0 while locked: used instead
uniform float ev_scale;       // 2^EV
uniform vec2 tone;            // the curve's softening (bodies/px), at most y of the white point
uniform float frame_time;     // seconds since the last frame, 0 paused
uniform float fade_time;      // seconds
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);

void main() {
    vec2 uv = gl_TexCoord[0].xy;
    vec4 old = texture2D(trails, uv);
    vec4 light = max(texture2D(deposits, uv), texture2D(swept, uv));
    float white = (locked_white > 0.0 ? locked_white
                                      : texelFetch(exposure, ivec2(0, 0), 0).r) / ev_scale;
    float beta = min(tone.x, max(white, 1e-30) * tone.y);
    float A = tone_asinh(max(white, 1e-30) / beta);
    bool old_selected = old.a < 0.0;
    float age = (old_selected ? -1.0 - old.a : old.a) + frame_time;
    float old_level = age < fade_time
            ? (old_selected ? 1.0 : min(tone_asinh(dot(old.rgb, LUMA) / beta) / A, 1.0))
                      * (1.0 - age / fade_time)
            : 0.0;
    float I = dot(light.rgb, LUMA);
    bool selected = light.a * SELECT_COVERAGE_GAIN >= 1.0;
    float level = selected ? 1.0 : min(tone_asinh(I / beta) / A, 1.0);
    vec3 hue = light.rgb / max(max(light.r, max(light.g, light.b)), 1e-30);
    vec3 old_hue = old.rgb / max(max(old.r, max(old.g, old.b)), 1e-30);
    bool other = any(greaterThan(abs(hue - old_hue), vec3(TRAIL_HUE_TOLERANCE)));
    if (other && I >= TRAIL_TAKEOVER_MIN) {
        level = max(level, min(tone_asinh(max(I, 1.0) / beta) / A, 1.0));
    }
    if (I > 0.0 && level >= old_level) {
        // Another colour's light as it shows now, under what this light leaves uncovered
        vec3 under = other && !old_selected && old_level > 0.0
                ? old.rgb
                          * (beta * tone_sinh(old_level * A) / dot(old.rgb, LUMA) * max(0.0, 1.0 - I))
                : vec3(0.0);
        gl_FragColor = vec4(light.rgb + under, selected ? -1.0 : 0.0);
    }
    else {
        gl_FragColor = old_level > 0.0 ? vec4(old.rgb, old_selected ? -1.0 - age : age) : vec4(0.0);
    }
}
