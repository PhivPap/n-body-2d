// A body (a point), or an end of its trail segment (a line). The vertex colour holds the body's
// render group (r), highlight and size cue (g) and depth code (b, a: see BodyVertex.hpp), the
// texture coordinates its speed (x) or its velocity along the line of sight (y) relative to the
// reference frame (m/s, write_velocities()). Only the Speed and Doppler modes read the velocities,
// with VELOCITY defined: the driver only transfers the vertex attributes a shader reads, and the
// transfer of 1M vertices costs a GPU simulation as much as the rest of the renderer. A world
// trail's segment (WORLD) also holds its age in the coordinate its mode doesn't read, and its older
// end its width and its light instead (WorldTrails::segments()). The cue factor C scales the body's
// light (the distance ratio's power -k, from at most 1 / CUE_MIN_DISTANCE_FRACTION, and the size
// factor: Cue.hpp mirrors this). At C = 1 the arithmetic is the plain splat's. A body with a radius
// (BodyVertex::SIZED) has no point among the others'.
// With DISCS, the code's log2 (its distance) goes on, for the discs it may be behind. A disc's
// quad (DISC: its body's vertex at the corners of its silhouette's bounds) takes the body's light,
// in its own colour also when selected, and its sphere from `disc_data` (Disc::append()).

uniform vec4 group_style[MAX_RENDER_GROUPS];  // rgb linear, unit luminance; a brightness, 0: hidden
uniform int color_mode;                       // ColorMode: White, Groups, Speed, Doppler, Density
uniform vec3 select_color;                    // linear, unit luminance
uniform float body_diameter;                  // pixels: a tent splat at 1, else a disc
uniform float depth_cue;                      // k: 0 without a depth cue
#ifdef VELOCITY
uniform vec3 speed_stops[MAX_RAMP_STOPS];     // linear
uniform int speed_stop_count;
uniform vec3 doppler_stops[MAX_RAMP_STOPS];   // linear
uniform int doppler_stop_count;
uniform float velocity_scale;                 // m/s, > 0
#endif
out vec3 deposit;     // HDR, so not gl_FrontColor, which is clamped to [0, 1]
out float selected;   // 1 for a highlighted body, which the tonemap shows in the selection colour
out float splat;      // pixels: a tent's half-width, a disc's radius
out float inv_splat;  // a tent's 1 / splat, exactly 1 at 1
out float extent;     // the point's size in pixels
#ifdef WORLD
out float age;        // seconds
out vec2 drawn;       // its older end's: half its width, pixels, and its light a pixel
#endif
#ifdef DISCS
out float occlusion;  // log2 of the squared distance ratio (orthographic: behind the front plane)
#endif
#ifdef DISC
uniform sampler2D disc_data;                  // a row a disc: Disc::DATA_TEXELS texels, and in a
                                              // lit scene its shadows (DISC_SHADOWS on)
flat out vec4 sphere;
flat out vec4 depths;
flat out vec4 view;
flat out vec4 lighting;                       // its centre's camera coordinates over d_t, lit
flat out float disc_index;
out vec2 window_px;
#endif
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);

#ifdef VELOCITY
// Ramp colour at t in [0, 1], of unit luminance
vec3 ramp(vec3 stops[MAX_RAMP_STOPS], int count, float t) {
    float x = clamp(t, 0.0, 1.0) * float(count - 1);
    int k = min(int(x), count - 2);
    vec3 c = mix(stops[k], stops[k + 1], x - float(k));
    return c / dot(c, LUMA);
}
#endif

void main() {
#ifdef WORLD
    age = color_mode == 3 ? gl_MultiTexCoord0.x : gl_MultiTexCoord0.y;
    drawn = gl_MultiTexCoord0.xy;
#endif
    int group = min(int(gl_Color.r * 255.0 + 0.5), MAX_RENDER_GROUPS - 1);
    int flags = int(gl_Color.g * 255.0 + 0.5);
    vec4 style = group_style[group];
    float code = floor(gl_Color.b * 255.0 + 0.5) * 256.0 + floor(gl_Color.a * 255.0 + 0.5);
#ifdef DISC
    code -= 32768.0;
    bool point = true;
#else
    bool point = code < 32768.0;  // not drawn apart
#endif
    if (!(style.a > 0.0) || !point) {  // hidden: outside the clip volume
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        gl_PointSize = 1.0;
        deposit = vec3(0.0);
        selected = 0.0;
        splat = 1.0;
        inv_splat = 1.0;
        extent = 1.0;
        return;
    }
    vec3 c = vec3(1.0);  // White and Density: every body alike (white has unit luminance)
    float brightness = 1.0;
    if (color_mode == 1 || color_mode == 2 || color_mode == 3) {
        brightness = style.a;
        if (color_mode == 1) {
            c = style.rgb;
        }
#ifdef VELOCITY
        else if (color_mode == 2) {
            c = ramp(speed_stops, speed_stop_count, gl_MultiTexCoord0.x / velocity_scale);
        }
        else {  // receding (y > 0): the red end
            c = ramp(doppler_stops, doppler_stop_count,
                    0.5 + 0.5 * gl_MultiTexCoord0.y / velocity_scale);
        }
#endif
    }
    selected = float(flags & 1);
#ifndef DISC
    if (selected > 0.0 && color_mode != 4) {
        c = select_color;
    }
#endif
    // The cues' log2: k log2(d_t / max(d, d_min)), from the bfloat16 of (d / d_t)^2, and the size
    // factor's
    float exponent = floor(code / 128.0);
    float log2_ratio_sq = exponent - 127.0 + log2(1.0 + (code - 128.0 * exponent) / 128.0);
#ifdef DISCS
    occlusion = log2_ratio_sq;
#endif
    float depth = depth_cue * min(-0.5 * log2_ratio_sq, CUE_DEPTH_LOG2_MAX);
    int size_code = flags >> 1;  // 0: dark, a black hole
    float size = (float(size_code) - CUE_SIZE_NEUTRAL) / CUE_SIZE_STEPS_PER_OCTAVE;
    float factor = size_code == 0 ? 0.0 : depth + size != 0.0 ? exp2(depth + size) : 1.0;
#ifdef DISC
    int disc = gl_VertexID / 6;  // two triangles a disc
    sphere = texelFetch(disc_data, ivec2(0, disc), 0);
    depths = texelFetch(disc_data, ivec2(1, disc), 0);
    view = texelFetch(disc_data, ivec2(2, disc), 0);
    lighting = texelFetch(disc_data, ivec2(3, disc), 0);
    disc_index = float(disc);
    window_px = gl_Vertex.xy;
#endif
    splat = 1.0;
    inv_splat = 1.0;
    extent = 1.0;
#if !defined(DISC) && !defined(WORLD)
    if (body_diameter <= 1.0) {  // a tent of 2x2 pixels
        extent = 2.0;
    }
    else {
        splat = 0.5 * body_diameter;
        extent = ceil(body_diameter) + 2.0;
    }
#endif
    deposit = c * brightness * factor;
    gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;
    gl_PointSize = extent;
}
