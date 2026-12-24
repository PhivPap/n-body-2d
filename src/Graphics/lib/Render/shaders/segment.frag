// The body's profile at the pixel's distance from the segment: its tent across the line (bodies
// 1 px wide) or its anti-aliased disc, which at a width of 1 px is that tent. A world trail's
// segment (WORLD) is that light as the tonemap shows a trail of its age: in its hue at its age's
// share of its level, or of the level that its line gives (a body's with a radius), alpha the
// selection's share. Depth tested, light that half covers a pixel hides what is drawn after it
// there: its depth is its age, or for a body with a radius its line's place among the lines, in
// front of all those. Light that covers less, or the round cap over the segment before it, takes
// depth 1 and hides nothing: the brighter of each channel.
// With DISCS, a line behind the nearest disc at a pixel (its depth there between its ends') is
// hidden by as much as the disc covers it, as bodies are.

uniform int kernel;  // 1: tent, 2: disc
flat in vec3 segment_deposit;
flat in float segment_selected;
flat in float segment_splat;
flat in float segment_inv_splat;
flat in vec4 ends;
#ifdef DISCS
uniform sampler2D nearest;  // the nearest disc: its depth, coverage and index
flat in vec2 segment_occlusion;
#endif
#ifdef WORLD
uniform sampler2D exposure;  // 1x1: the auto white point
uniform float locked_white;  // > 0 while locked: used instead
uniform float ev_scale;
uniform vec2 tone;  // the curve's softening (bodies/px), at most y of the white point
uniform float fade_time;     // seconds
flat in float segment_age;
flat in float segment_level;
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);
#endif

void main() {
    vec2 p = gl_FragCoord.xy - ends.xy;
    vec2 line = ends.zw - ends.xy;
    float t = dot(p, line) / max(dot(line, line), 1e-6);  // along it, from 0 to 1
    float d = length(p - line * clamp(t, 0.0, 1.0));
#ifdef WORLD
    float w = clamp(segment_splat + 0.5 - d, 0.0, 1.0);
#else
    float w = kernel == 1 ? max(0.0, 1.0 - d * segment_inv_splat)
                          : clamp(segment_splat + 0.5 - d, 0.0, 1.0);
#endif
#ifdef DISCS
    vec4 front = texelFetch(nearest, ivec2(gl_FragCoord.xy), 0);
    if (mix(segment_occlusion.x, segment_occlusion.y, clamp(t, 0.0, 1.0)) > front.r) {
        w *= 1.0 - front.g;
    }
#endif
    if (w <= 0.0) {
        discard;
    }
#ifdef WORLD
    float shown = 1.0 - segment_age / fade_time;
    if (!(shown > 0.0)) {
        discard;
    }
    vec3 c = segment_deposit * w;
    float I = dot(c, LUMA);
    float white = (locked_white > 0.0 ? locked_white
                                      : texelFetch(exposure, ivec2(0, 0), 0).r) / ev_scale;
    float beta = min(tone.x, max(white, 1e-30) * tone.y);
    float A = tone_asinh(max(white, 1e-30) / beta);
    // What a line half covers has half its light, encoded, or lines between two rows would be dim
    float covered = w > 0.0031308 ? 1.055 * pow(w, 1.0 / 2.4) - 0.055 : 12.92 * w;
    float level = segment_level > 0.0 ? segment_level * covered
                                      : min(tone_asinh(I / beta) / A, 1.0);
    c *= I > 0.0 ? beta * tone_sinh(level * shown * A) / I : 0.0;
    bool selected = segment_selected * w * SELECT_COVERAGE_GAIN >= 1.0;
    gl_FragColor = vec4(c, selected ? shown : 0.0);
    gl_FragDepth = !(w >= TRAIL_TAKEOVER_MIN && t >= 0.0) ? 1.0
                   : segment_level > 0.0 ? float(gl_PrimitiveID) / 2097152.0
                                         : 0.5 + 0.5 * segment_age / fade_time;
#else
    gl_FragColor = vec4(segment_deposit, segment_selected) * w;
#endif
}
