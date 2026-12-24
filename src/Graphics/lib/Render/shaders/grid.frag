// A pixel's lines across x and across y, faded where the plane is seen edge-on. With DISCS, the
// plane behind the nearest disc of a pixel is hidden by as much as the disc covers the pixel: its
// depth there as the discs' are measured (Cue.hpp), in perspective its distance from the eye over
// d_t, in orthographic its depth behind the discs' front plane over d_t, in front of which
// nothing is hidden.

uniform vec2 centre;      // the square's centre from the grid's origin, in units
uniform float radius;     // the square's radius in units
uniform bool perspective;
uniform vec3 eye;         // from the square's centre, in its radii
uniform float view_sine;  // orthographic: the sine of the view's angle to the plane
uniform vec4 color;
#ifdef DISCS
uniform sampler2D nearest;  // the nearest disc: its depth, coverage and index
uniform vec3 forward;
uniform vec2 depth_scale;   // the square's radius, and the discs' front plane's depth, over d_t
#endif
in vec2 plane;

// GridMath::lines(). With u the level whose lines would be GRID_MIN_SPACING_PX apart here, level
// k's are GRID_SPACING_FACTOR^(k - u) times that apart, at a weight of
// (k - u) GRID_LOG2_FACTOR / GRID_LOG2_FULL_OVER_MIN: a logarithm a pixel, not a level, and no
// divisions (an integrated GPU's grid took 0.87 ms at 1600x900 with them). A line w px wide
// covers a pixel up to (w + 1) / 2 px from it.
float lines(float p, float units_per_px) {
    float u = log2(GRID_MIN_SPACING_PX * units_per_px) / GRID_LOG2_FACTOR;
    float level = clamp(floor(u) + 1.0, 0.0, float(GRID_LEVEL_SPAN));
    float per_unit = exp2(-level * GRID_LOG2_FACTOR);  // lines per unit
    float spacing_px = GRID_MIN_SPACING_PX * exp2((level - u) * GRID_LOG2_FACTOR);
    float lit = 0.0;
    for (int k = 0; k < GRID_LEVELS; k++) {
        float weight = clamp((level + float(k) - u) * GRID_LOG2_FACTOR / GRID_LOG2_FULL_OVER_MIN,
                0.0, 1.0);
        float reach = 1.0 + GRID_HALF_WIDENING_PX * clamp(2.0 * weight - 1.0, 0.0, 1.0);
        float coverage =
                clamp(reach - abs(fract(p * per_unit + 0.5) - 0.5) * spacing_px, 0.0, 1.0);
        lit = max(lit, weight * coverage);
        per_unit *= 1.0 / GRID_SPACING_FACTOR;
        spacing_px *= GRID_SPACING_FACTOR;
    }
    return lit;
}

void main() {
    // From the grid's origin, a multiple of the coarsest spacing drawn, so that every level's
    // lines are at the multiples of its spacing
    vec2 p = centre + plane * radius;
    // Units per pixel across the lines of constant x, and across those of constant y
    vec2 per_px = max(vec2(length(vec2(dFdx(p.x), dFdy(p.x))), length(vec2(dFdx(p.y), dFdy(p.y)))),
            vec2(1e-30));
    float sine = perspective ? abs(eye.z) / length(vec3(plane, 0.0) - eye) : view_sine;
    float fade = smoothstep(GRID_EDGE_ON_MIN, GRID_EDGE_ON_FULL, sine);
    if (fade == 0.0) {  // edge-on
        discard;
    }
    float lit = max(lines(p.x, per_px.x), lines(p.y, per_px.y));
    float alpha = color.a * lit * fade;
#ifdef DISCS
    vec4 front = texelFetch(nearest, ivec2(gl_FragCoord.xy), 0);
    if (front.g > 0.0) {
        vec3 offset = vec3(plane, 0.0) - eye;
        float ratio = perspective ? length(offset) * depth_scale.x
                                  : dot(offset, forward) * depth_scale.x - depth_scale.y;
        if (ratio > 0.0 && 2.0 * log2(ratio) > front.r) {
            alpha *= 1.0 - front.g;
        }
    }
#endif
    gl_FragColor = vec4(color.rgb, alpha);
}
