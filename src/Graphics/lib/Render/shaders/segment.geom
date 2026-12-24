// A trail segment, the line from where a body was last frame, as a rectangle along it as wide as
// the body's light reaches: the fragment shader gives it the body's profile across the line, so
// the segment is the body swept along it. Its round ends are the body's own splats, this frame's
// and last frame's (in the trails), so the rectangle stops at the line's ends: fragments are most
// of what trails cost. A world trail's segment (WORLD) is as wide and as bright as its line says,
// and its rectangle starts as far before the line as the light reaches, which rounds the joint with
// the segment before it: no splats there. With DISCS, the line's ends' depths go on (a world
// trail's, its samples'), for the discs it may pass behind.

layout(lines) in;
layout(triangle_strip, max_vertices = 4) out;
uniform vec2 target_size;      // pixels
uniform int kernel;            // 1: tent, 2: disc
#ifdef WORLD
in float age[];
in vec2 drawn[];               // the older end's: half its width, pixels, and its light a pixel,
                               // or below 0 how bright it shows, whatever its body's light
flat out float segment_age;
flat out float segment_level;  // that, else 0
#endif
in vec3 deposit[];
in float selected[];
in float splat[];              // its body's at the head (the second vertex), pixels
in float inv_splat[];
#ifdef DISCS
in float occlusion[];
flat out vec2 segment_occlusion;  // at the line's ends
#endif
flat out vec3 segment_deposit;
flat out float segment_selected;
flat out float segment_splat;
flat out float segment_inv_splat;
flat out vec4 ends;            // the line's, in gl_FragCoord's pixels

void main() {
    vec2 a = (gl_in[0].gl_Position.xy / gl_in[0].gl_Position.w * 0.5 + 0.5) * target_size;
    vec2 b = (gl_in[1].gl_Position.xy / gl_in[1].gl_Position.w * 0.5 + 0.5) * target_size;
    // How far from its centre the body's light reaches, pixels
#ifdef WORLD
    float half_width = drawn[0].x;
    float reach = half_width + 0.5;
    vec3 light = deposit[1] * abs(drawn[0].y);
#else
    float half_width = splat[1];
    float reach = kernel == 1 ? half_width : half_width + 0.5;
    vec3 light = deposit[1];
#endif
    vec2 along = b != a ? normalize(b - a) : vec2(1.0, 0.0);
    vec2 across = vec2(-along.y, along.x) * reach;
#ifdef WORLD
    vec2 start = a - along * reach;
#else
    vec2 start = a;
#endif
    vec2 corners[4] = vec2[4](start - across, start + across, b - across, b + across);
    for (int k = 0; k < 4; k++) {
        gl_Position = vec4(corners[k] / target_size * 2.0 - 1.0, 0.0, 1.0);
        segment_deposit = light;
        segment_selected = selected[1];
        segment_splat = half_width;
        segment_inv_splat = inv_splat[1];
        ends = vec4(a, b);
#ifdef WORLD
        segment_age = age[1];
        segment_level = max(-drawn[0].y, 0.0);
        gl_PrimitiveID = gl_PrimitiveIDIn;
#endif
#ifdef DISCS
        segment_occlusion = vec2(occlusion[0], occlusion[1]);
#endif
        EmitVertex();
    }
    EndPrimitive();
}
