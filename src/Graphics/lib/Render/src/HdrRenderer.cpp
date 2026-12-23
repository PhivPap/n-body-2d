#include "Render/HdrRenderer.hpp"

#include <GL/gl.h>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

#include "Constants/Constants.hpp"
#include "Render/BodyVertex.hpp"
#include "Render/Colors.hpp"
#include "Render/Cue.hpp"
#include "Render/FloatTarget.hpp"
#include "Render/Lighting.hpp"
#include "Render/ToneMath.hpp"
#include "fmt/format.h"


namespace {
// A body (a point), or an end of its trail segment (a line). The vertex colour holds the body's
// render group (r), highlight and size cue (g) and depth code (b, a: see BodyVertex.hpp), the
// texture coordinates its speed (x) or its velocity along the line of sight (y) relative to the
// reference frame (m/s, write_velocities()). Only the Speed and Doppler modes read the velocities,
// with VELOCITY defined: the driver only transfers the vertex attributes a shader reads, and the
// transfer of 1M vertices costs a GPU simulation as much as the rest of the renderer. A world
// trail's segment (WORLD) also holds its age in the coordinate its mode doesn't read
// (WorldTrails::segments()). The cue factor C scales the body's light (the distance ratio's power
// -k, from at most 1 / CUE_MIN_DISTANCE_FRACTION, and the size factor: Cue.hpp mirrors this). At
// C = 1 the arithmetic is the plain splat's. A body drawn at its real size (BodyVertex::DISC) has
// no point.
// With DISCS, the code's log2 (its distance) goes on, for the discs it may be behind. A disc's
// quad (DISC: its body's vertex at the corners of its silhouette's bounds) takes the body's light,
// in its own colour also when selected, and its sphere from `disc_data` (Disc::append(), and a
// fourth texel: where its centre was last frame and is now, in window pixels); with SWEEP, the
// quad goes round the capsule it swept since, with its light on the whole, less the share that
// shadows take of it (the disc's shadows, after its data: Shadow::Frame::append_disc()).
constexpr std::string_view deposit_vertex_shader = R"glsl(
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
#endif
#ifdef DISCS
out float occlusion;  // log2 of the squared distance ratio (orthographic: behind the front plane)
#endif
#ifdef DISC
uniform sampler2D disc_data;                  // a row a disc: Disc::DATA_TEXELS texels, its sweep,
                                              // and in a lit scene its shadows (DISC_SHADOWS on)
uniform int light_count;                      // the stars lighting lit discs (Lighting.hpp)
uniform vec4 lights[LIGHTS_MAX];              // their camera coordinates and radii over d_t
flat out vec4 sphere;
flat out vec4 depths;
flat out vec4 view;
flat out vec4 lighting;                       // its centre's camera coordinates over d_t, lit
flat out float disc_index;
out vec2 window_px;
#endif
#ifdef SWEEP
flat out vec4 sweep;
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

#ifdef DISC
// The Lambert sphere's phase function at cos(alpha): its light over its light at full phase
float lambert_phase(float c) {
    return (sqrt(max(1.0 - c * c, 0.0)) + (PI - acos(clamp(c, -1.0, 1.0))) * c) / PI;
}

// What the stars give a lit disc on the whole, its light's share: sum (R / r)^2 Phi(alpha), the
// eye at the origin in perspective, along -z in orthographic
float lit_share(vec3 centre, bool orthographic) {
    vec3 to_eye = orthographic ? vec3(0.0, 0.0, -1.0) : normalize(-centre);
    float share = 0.0;
    for (int s = 0; s < light_count; s++) {
        vec3 to_light = lights[s].xyz - centre;
        float r = length(to_light);
        share += (lights[s].w / r) * (lights[s].w / r) * lambert_phase(dot(to_light / r, to_eye));
    }
    return share;
}
#endif

void main() {
#ifdef WORLD
    age = color_mode == 3 ? gl_MultiTexCoord0.x : gl_MultiTexCoord0.y;
#endif
    int group = min(int(gl_Color.r * 255.0 + 0.5), MAX_RENDER_GROUPS - 1);
    int flags = int(gl_Color.g * 255.0 + 0.5);
    vec4 style = group_style[group];
    float code = floor(gl_Color.b * 255.0 + 0.5) * 256.0 + floor(gl_Color.a * 255.0 + 0.5);
#ifdef DISC
    code -= 32768.0;
    bool point = true;
#else
    bool point = code < 32768.0;  // not drawn as a disc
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
    splat = 1.0;
    inv_splat = 1.0;
    extent = 1.0;
#ifdef SWEEP
    // The corners of the box round the capsule, a pixel more for its anti-aliased edge; a quad of
    // nothing for a disc that didn't move
    sweep = texelFetch(disc_data, ivec2(4, disc), 0);
    if (lighting.w > 0.0) {  // its light on the whole
        factor *= lit_share(lighting.xyz, view.w > 0.0);
        if (textureSize(disc_data, 0).x > DISC_SHADOWS) {
            factor *= 1.0 - texelFetch(disc_data, ivec2(DISC_SHADOWS + 1, disc), 0).z;
        }
    }
    vec2 reach = sweep.xy != sweep.zw ? vec2(depths.w + 1.5) : vec2(0.0);
    vec2 lo = min(sweep.xy, sweep.zw) - reach;
    vec2 hi = max(sweep.xy, sweep.zw) + reach;
    int corner = gl_VertexID - 6 * disc;  // (left, top), (right, top), (left, bottom), ...
    window_px = vec2(corner == 1 || corner == 3 || corner == 4 ? hi.x : lo.x,
            corner == 2 || corner == 4 || corner == 5 ? hi.y : lo.y);
#endif
#else
    inv_splat = 1.0;
    if (body_diameter <= 1.0) {  // a tent of 2x2 pixels
        splat = 1.0;
        extent = 2.0;
    }
    else {
        splat = 0.5 * body_diameter;
        extent = ceil(body_diameter) + 2.0;
    }
#endif
    deposit = c * brightness * factor;
#ifdef SWEEP
    gl_Position = gl_ModelViewProjectionMatrix * vec4(window_px, 0.0, 1.0);
#else
    gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;
#endif
    gl_PointSize = extent;
}
)glsl";
// With DISCS, a body behind the nearest disc at a pixel (see disc_fragment_shader) is hidden by as
// much as the disc covers the pixel
constexpr std::string_view deposit_fragment_shader = R"glsl(
uniform int kernel;  // 1: tent (bodies 1 px wide), 2: disc
in vec3 deposit;
in float selected;
in float splat;
in float inv_splat;
in float extent;
#ifdef DISCS
uniform sampler2D nearest;  // the nearest disc: its depth, coverage and index
in float occlusion;
#endif

void main() {
    float w;  // how much of the pixel the splat covers
    if (kernel == 1) {  // bilinear weights of the pixels around the body: 2x2 summing to 1
        vec2 d = abs(gl_PointCoord - 0.5) * extent;
        w = max(0.0, 1.0 - d.x * inv_splat) * max(0.0, 1.0 - d.y * inv_splat);
    }
    else {  // anti-aliased disc
        w = clamp(splat + 0.5 - length(gl_PointCoord - 0.5) * extent, 0.0, 1.0);
    }
#ifdef DISCS
    vec4 front = texelFetch(nearest, ivec2(gl_FragCoord.xy), 0);
    if (occlusion > front.r) {
        w *= 1.0 - front.g;
    }
#endif
    gl_FragColor = vec4(deposit, selected) * w;  // alpha: how much of the pixel the selection covers
}
)glsl";
// A body drawn at its real size, over the quad of its silhouette's bounds: its line of sight
// through the pixel's centre ray cast against its sphere, the pixel covered by as much as its
// centre is inside the silhouette (anti-aliased, by the angle from the sphere's centre in pixels),
// where it meets the sphere (its limb beside it) the pixel's depth: the squared ratio to d_t of
// its distance from the eye, or orthographic of its depth behind the front plane, as depth codes
// measure them (Cue.hpp). DISC_DEPTH keeps the nearest disc of every pixel: its depth's log2, its
// coverage and its index, by a depth test. Then each disc's light, spread over its area
// (Disc::light_per_px()), covers its pixels, as much as the nearest disc leaves of them if it is
// behind it; and a selected disc's alpha marks its rim, SELECT_RIM_PX wide, which the tonemap shows
// in the selection colour. A disc's trail segment (SWEEP: the capsule it swept since the last
// frame, as wide as it is on screen) carries that light too, all of it the selection's if it is
// selected, as segments do, but where a nearer disc hides its centre's depth.
// Shadows on a lit disc (Shadow.hpp, which this mirrors), from its texels after its data: each
// star's light times the share of the star's disc that the casters between them leave in view
// from the pixel's place on the sphere (star_visible()), and times what the disc's ring lets by
// on its way to the star (ring_passes(): its shadow), then all of it times what the ring lets by
// towards the eye (the disc seen through its ring).
constexpr std::string_view disc_fragment_shader = R"glsl(
in vec3 deposit;
in float selected;
flat in vec4 sphere;  // perspective: its centre's direction, its angular radius; orthographic: its
                      // centre and radius in pixels
flat in vec4 depths;  // perspective: its distance / d_t; orthographic: its depth behind the front
                      // plane; its radius / d_t; its light a pixel over its splat's
flat in vec4 view;    // where the view's axis meets the window, the focal length or the scale,
                      // 1 in orthographic
flat in vec4 lighting;  // its centre's camera coordinates over d_t, and 1 if stars light it
flat in float disc_index;
in vec2 window_px;    // the pixel's centre, y down
#ifndef DISC_DEPTH
uniform sampler2D nearest;
uniform int light_count;
uniform vec4 lights[LIGHTS_MAX];  // the stars' camera coordinates and radii over d_t
#endif
#ifdef SWEEP
flat in vec4 sweep;   // where its centre was last frame and is now

void main() {
    vec2 p = window_px - sweep.xy;
    vec2 line = sweep.zw - sweep.xy;
    float t = clamp(dot(p, line) / max(dot(line, line), 1e-6), 0.0, 1.0);
    float w = clamp(depths.w + 0.5 - length(p - line * t), 0.0, 1.0);
    vec4 front = texelFetch(nearest, ivec2(gl_FragCoord.xy), 0);
    if (2.0 * log2(depths.x) > front.r) {
        w *= 1.0 - front.g;
    }
    if (w <= 0.0) {
        discard;
    }
    gl_FragColor = vec4(deposit * depths.z, selected) * w;
}
#else
#ifndef DISC_DEPTH
uniform sampler2D disc_data;  // see the vertex shader
uniform sampler2D rings;      // the rings' covered shares, RING_BINS a row, a row a ring

// The area that two circles of the radii a and b share, their centres d apart
float overlap(float a, float b, float d) {
    float small = min(a, b), big = max(a, b);
    if (!(d < small + big)) {
        return 0.0;
    }
    if (d <= big - small) {
        return PI * small * small;
    }
    float c = clamp(((d - big) * (d + big) + small * small) / (2.0 * d * small), -1.0, 1.0);
    float s = sqrt(1.0 - c * c);
    float u = small * s / big, u_sq = u * u;
    float segment = u < 0.3 ? u * u_sq * (2.0 / 3.0 + u_sq * (1.0 / 5.0 + u_sq * (3.0 / 28.0
                                                                + u_sq * (5.0 / 72.0))))
                            : asin(u) - u * sqrt(1.0 - u_sq);
    return small * small * (acos(c) - s * c) + big * big * segment;
}

// The share of a star's disc that a sphere leaves in view from `q` from the sphere's centre:
// `axis` from the star's centre to the sphere's, `far` apart. As Shadow::visible(): the radii on
// the sky as sines, and the sine of how far the star's centre is outside the sphere's limb from
// the triangle's sides, since arc sines and tangents are only good to 1e-4 here.
float star_visible(vec3 q, vec3 axis, float far, float star_radius, float radius) {
    float depth = dot(q, axis);
    float across = length(q - depth * axis);
    float to_sphere_sq = dot(q, q);
    float to_star = sqrt(across * across + (depth + far) * (depth + far));
    if (!(to_sphere_sq < to_star * to_star)) {
        return 1.0;
    }
    if (to_sphere_sq <= radius * radius) {
        return 0.0;
    }
    float root = sqrt(to_sphere_sq - radius * radius);
    float along = to_sphere_sq + far * depth, aside = far * across;
    float outside = (aside * root - along * radius) / (to_sphere_sq * to_star);
    float star = min(star_radius / to_star, 1.0);
    if (!(along * root + aside * radius > 0.0) || !(outside < star) || !(star > 0.0)) {
        return 1.0;
    }
    float sphere = radius / sqrt(to_sphere_sq);
    if (sphere >= star && !(outside > -star)) {  // all of it behind the sphere: exactly none
        return 0.0;
    }
    return clamp(1.0 - overlap(star, sphere, sphere + outside) / (PI * star * star), 0.0, 1.0);
}

// The share of the light that passes a ring from `from` (from its host's centre) along the unit
// `direction`, as far as `reach`. `ring`: its plane's normal and its row + 1; `span`: its inner
// radius squared and its bins, of equal areas, per unit of length squared.
float ring_passes(vec3 from, vec3 direction, float reach, vec4 ring, vec4 span) {
    float along = dot(direction, ring.xyz);
    float height = dot(from, ring.xyz);
    if (!(height * along < 0.0)) {
        return 1.0;
    }
    float way = -height / along;
    if (!(way < reach)) {
        return 1.0;
    }
    vec3 at = from + way * direction;
    float u = (dot(at, at) - span.x) * span.y - 0.5;
    if (!(u > -1.0) || !(u < float(RING_BINS))) {
        return 1.0;
    }
    float bin = floor(u);
    int k = int(bin), row = int(ring.w) - 1;
    float low = k < 0 ? 0.0 : texelFetch(rings, ivec2(k, row), 0).r;
    float high = k + 1 >= RING_BINS ? 0.0 : texelFetch(rings, ivec2(k + 1, row), 0).r;
    float covered = low + (high - low) * (u - bin);
    if (!(covered > 0.0)) {
        return 1.0;
    }
    return pow(1.0 - covered, 1.0 / max(abs(along), RING_MU_MIN));
}
#endif

void main() {
    vec3 through = vec3((window_px - view.xy) / view.z, 1.0);
    vec3 ray = normalize(through);
    float cos_phi = dot(ray, sphere.xyz);
    float sin_phi = length(cross(ray, sphere.xyz));
    float phi = atan(sin_phi, cos_phi);  // from the sphere's centre
    // Its gradient on screen, by how the line of sight turns with the pixel: taken from the pixels
    // beside (dFdx), it was wrong next to the centre, and so was a disc a pixel or two wide, which
    // gave 0.4 to 1.3 of its light by where it sat on them. At the centre itself, 0: covered.
    vec3 aside = sphere.xyz - cos_phi * ray;
    float phi_per_px = length(aside.xy)
                       / (max(length(aside), 1e-30) * length(through) * view.z);
    float edge;  // how far inside the silhouette the pixel's centre is, pixels
    float log2_ratio_sq;
    if (view.w > 0.0) {
        float rho = length(window_px - sphere.xy) / sphere.z;  // in radii from its centre
        edge = sphere.z * (1.0 - rho);
        log2_ratio_sq = 2.0 * log2(depths.x - depths.y * sqrt(max(1.0 - rho * rho, 0.0)));
    }
    else {
        edge = (sphere.w - phi) / phi_per_px;
        float sin_alpha = sin(sphere.w);
        log2_ratio_sq = 2.0 * log2(depths.x * (cos_phi - sqrt(max(sin_alpha * sin_alpha
                                                                       - sin_phi * sin_phi,
                                                               0.0))));
    }
    float coverage = clamp(edge + 0.5, 0.0, 1.0);
    if (!(coverage > 0.0)) {
        discard;
    }
#ifdef DISC_DEPTH
    gl_FragColor = vec4(log2_ratio_sq, coverage, disc_index, 0.0);
    gl_FragDepth = clamp(0.5 + log2_ratio_sq / 512.0, 0.0, 1.0);
#else
    vec4 front = texelFetch(nearest, ivec2(gl_FragCoord.xy), 0);
    float w = coverage * (front.b == disc_index ? 1.0 : 1.0 - front.g);
    float shown = w;  // the selection's rim, lit or not
    // A lit disc: 1.5 max(0, n.l) (R / r)^2 a star, its surface's normal n where the pixel's line
    // of sight meets it, whose mean over the disc is the phase function
    if (lighting.w > 0.0) {
        vec3 n;
        if (view.w > 0.0) {  // orthographic: the hemisphere facing the eye, along -z
            vec2 q = (window_px - sphere.xy) / sphere.z;
            n = normalize(vec3(q, -sqrt(max(1.0 - dot(q, q), 0.0))));  // the limb's beyond it
        }
        else {
            float sin_alpha = sin(sphere.w);
            n = normalize(ray * (cos_phi - sqrt(max(sin_alpha * sin_alpha - sin_phi * sin_phi,
                                                    0.0)))
                          - sphere.xyz);
        }
        int row = int(disc_index);
        vec4 ring = vec4(0.0), span = vec4(0.0), casters = vec4(0.0);
        if (textureSize(disc_data, 0).x > DISC_SHADOWS) {
            ring = texelFetch(disc_data, ivec2(DISC_SHADOWS, row), 0);
            span = texelFetch(disc_data, ivec2(DISC_SHADOWS + 1, row), 0);
            casters = texelFetch(disc_data, ivec2(DISC_SHADOWS + 2, row), 0);
        }
        vec3 place = depths.y * n;  // the pixel's on the sphere, from its centre, over d_t
        float shade = 0.0;
        int caster = 0;
        for (int s = 0; s < light_count; s++) {
            vec3 to_light = lights[s].xyz - lighting.xyz;
            float r = length(to_light);
            float light =
                    1.5 * max(dot(n, to_light / r), 0.0) * (lights[s].w / r) * (lights[s].w / r);
            for (int last = caster + int(casters[s]); caster < last; caster++) {
                vec4 sphere_at = texelFetch(disc_data, ivec2(DISC_SHADOWS + 3 + 2 * caster, row), 0);
                vec4 axis = texelFetch(disc_data, ivec2(DISC_SHADOWS + 4 + 2 * caster, row), 0);
                light *= star_visible(place - sphere_at.xyz, axis.xyz, axis.w, lights[s].w,
                        sphere_at.w);
            }
            if (ring.w > 0.0) {
                light *= ring_passes(place, to_light / r, 1e30, ring, span);
            }
            shade += light;
        }
        w *= shade;
        if (ring.w > 0.0) {
            vec3 from_eye = lighting.xyz + place;  // perspective: the eye is the origin
            float reach = view.w > 0.0 ? 1e30 : length(from_eye);
            w *= ring_passes(place, view.w > 0.0 ? vec3(0.0, 0.0, -1.0) : -from_eye / reach, reach,
                    ring, span);
        }
    }
    gl_FragColor = vec4(deposit * depths.z * w,
            selected > 0.0 && edge < SELECT_RIM_PX ? shown : 0.0);
#endif
}
#endif
)glsl";
// A trail segment, the line from where a body was last frame, as a rectangle along it as wide as
// the body's light reaches: the fragment shader gives it the body's profile across the line, so
// the segment is the body swept along it. Its round ends are the body's own splats, this frame's
// and last frame's (in the trails), so the rectangle stops at the line's ends: fragments are most
// of what trails cost. A disc's segment also carries the light that travels with it, as a
// planet's moons: the light at its head beyond the brightest just outside it (not a crowd's), at
// most what its tail held last frame (not a cluster it just entered). Planets and their moons
// then leave even trails, not beads where their light added up each frame. A world trail's
// segment (WORLD) carries nothing, and its rectangle starts as far before the line as the light
// reaches, which rounds the joint with the segment before it: no splats there. With DISCS, the
// line's ends' depths go on (a world trail's, its samples'), for the discs it may pass behind.
constexpr std::string_view segment_geometry_shader = R"glsl(
layout(lines) in;
layout(triangle_strip, max_vertices = 4) out;
uniform vec2 target_size;      // pixels
uniform int kernel;            // 1: tent, 2: disc
#ifdef WORLD
in float age[];
flat out float segment_age;
#else
uniform bool carries;          // discs: the segment carries the light travelling with the body
uniform sampler2D deposits;    // this frame's light
uniform sampler2D old_trails;  // last frame's trails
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
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);

#ifndef WORLD

// The luminance of `light` at p's pixel, clamped into the window
float luminance_at(sampler2D light, vec2 p) {
    ivec2 pixel = clamp(ivec2(floor(p)), ivec2(0), ivec2(target_size) - 1);
    return dot(texelFetch(light, pixel, 0).rgb, LUMA);
}

// A disc's own luminance at p's pixel: its peak `own` times its coverage of that pixel
float own_at(vec2 p, float own) {
    return own * clamp(splat[1] + 0.5 - length(p - floor(p) - 0.5), 0.0, 1.0);
}
#endif

void main() {
    vec2 a = (gl_in[0].gl_Position.xy / gl_in[0].gl_Position.w * 0.5 + 0.5) * target_size;
    vec2 b = (gl_in[1].gl_Position.xy / gl_in[1].gl_Position.w * 0.5 + 0.5) * target_size;
    // How far from its centre the body's light reaches, pixels
    float reach = kernel == 1 ? splat[1] : splat[1] + 0.5;
    float carried = 1.0;
#ifndef WORLD
    float own = dot(deposit[1], LUMA);
    if (carries && own > 0.0) {
        float r = reach + 1.0;  // past its own light
        float around = max(max(luminance_at(deposits, b + vec2(r, 0.0)),
                                   luminance_at(deposits, b - vec2(r, 0.0))),
                max(luminance_at(deposits, b + vec2(0.0, r)),
                        luminance_at(deposits, b - vec2(0.0, r))));
        carried = max(1.0, min((luminance_at(deposits, b) - around) / own_at(b, own),
                                   luminance_at(old_trails, a) / own_at(a, own)));
    }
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
        segment_deposit = deposit[1] * carried;
        segment_selected = selected[1];
        segment_splat = splat[1];
        segment_inv_splat = inv_splat[1];
        ends = vec4(a, b);
#ifdef WORLD
        segment_age = age[1];
#endif
#ifdef DISCS
        segment_occlusion = vec2(occlusion[0], occlusion[1]);
#endif
        EmitVertex();
    }
    EndPrimitive();
}
)glsl";
// The body's profile at the pixel's distance from the segment: its tent across the line (bodies
// 1 px wide) or its anti-aliased disc. A world trail's segment (WORLD) is that light as the
// tonemap shows a trail of its age: in its hue at its age's share of its level, alpha the
// selection's share. Drawn newest first and depth tested, the newest light that half covers a
// pixel hides older light there, its depth its age, while light that covers less, or the round
// cap over the segment before it, takes depth 1 and hides nothing: the brighter of each channel.
// With DISCS, a line behind the nearest disc at a pixel (its depth there between its ends') is
// hidden by as much as the disc covers it, as bodies are.
constexpr std::string_view segment_fragment_shader = R"glsl(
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
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);
#endif

void main() {
    vec2 p = gl_FragCoord.xy - ends.xy;
    vec2 line = ends.zw - ends.xy;
    float t = dot(p, line) / max(dot(line, line), 1e-6);  // along it, from 0 to 1
    float d = length(p - line * clamp(t, 0.0, 1.0));
    float w = kernel == 1 ? max(0.0, 1.0 - d * segment_inv_splat)
                          : clamp(segment_splat + 0.5 - d, 0.0, 1.0);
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
    c *= I > 0.0 ? beta * tone_sinh(min(tone_asinh(I / beta) / A, 1.0) * shown * A) / I : 0.0;
    bool selected = segment_selected * w * SELECT_COVERAGE_GAIN >= 1.0;
    gl_FragColor = vec4(c, selected ? shown : 0.0);
    gl_FragDepth = w >= TRAIL_TAKEOVER_MIN && t >= 0.0 ? segment_age / fade_time : 1.0;
#else
    gl_FragColor = vec4(segment_deposit, segment_selected) * w;
#endif
}
)glsl";
// The phosphor, drawn as a sprite of the previous trails. A pixel holds the light it was given
// last and that light's age (alpha, seconds), or -1 - age where it showed the selection. It is
// shown at 1 - age / fade time of that light's display level (the selection's: 1), so that every
// trail fades out in the fade time. This frame's light takes the pixel if it is shown at least as
// bright, or if it holds TRAIL_TAKEOVER_MIN of a body's light of another colour and that body is
// shown at least as bright: a trail laid over another's replaces it where it half covers pixels,
// laid over it as far as it covers them (a body's light covers a pixel), while a trail overlapping
// itself keeps its brightest light.
constexpr std::string_view trail_fragment_shader = R"glsl(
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
)glsl";
// The image's brightest light in each BLOCK x BLOCK block: of the windows of 2x2 pixels that start
// in it, the one of the highest mean luminance (a bilinear tap between its pixels: the image is
// filtered smoothly for this pass), counted as what one pixel would hold of it: its mean, up to 4
// times that for a body alone, whose splat's 2x2 pixels hold all of its light wherever it is on
// them. How much alone, by how many times the mean of the 4x4 pixels around it the window's is,
// from 1 (a smooth field, whose pixels hold what the window's do) to 4, squared: a window by a
// dense field's straight edge (a quarter of the pixels around it empty) counts 3.7% more than the
// field, in proportion it would count a third more. A body's light is then measured the same
// wherever it sits on the pixels (ToneMath::block_light()): as each block's brightest pixel, a
// body between four pixels counted a quarter of one on a pixel, and the white point of a scene of
// few bodies went up and down as its brightest one moved.
// With DISCS (the nearest discs' coverage), a window that touches a disc counts as its mean: a
// disc is a surface, also at its limb, where little is around it. And where the block's brightest
// window is wholly on discs, its light goes on in g too, for the discs' own white point: the
// blocks whose brightest light is a disc's (reading the coverage of every window, to find the
// brightest one on discs, cost 0.15 ms a frame on NVIDIA at 1600x900).
constexpr std::string_view reduce_fragment_shader = R"glsl(
uniform sampler2D image;
uniform ivec2 image_size;
#ifdef UNMETERED
uniform int unmetered_count;               // the stars of a scene lit by them (Lighting.hpp)
uniform vec3 unmetered[UNMETERED_MAX];     // circles in the image's pixels, y up: centre, radius
#endif
#ifdef DISCS
uniform sampler2D nearest;                 // the nearest disc: coverage in g
const float INSIDE = 0.999;                // of a pixel's coverage: all of it on a disc
#endif
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);

// The mean luminance of the 2x2 pixels around a pixel corner (a tap at level 0: derivatives are
// undefined in the loop's divergent flow)
float window(vec2 corner) {
    return dot(textureLod(image, corner / vec2(image_size), 0.0).rgb, LUMA);
}

void main() {
    ivec2 base = ivec2(gl_FragCoord.xy) * BLOCK;
    float m = 0.0;
    vec2 brightest = vec2(1.0);
    for (int j = 0; j < BLOCK; j++) {
        for (int i = 0; i < BLOCK; i++) {
            ivec2 p = base + ivec2(i, j);  // the window's first pixel
            if (p.x < image_size.x - 1 && p.y < image_size.y - 1) {
                vec2 corner = vec2(p) + 1.0;
#ifdef UNMETERED
                bool star = false;
                for (int k = 0; k < unmetered_count; k++) {
                    star = star || distance(corner, unmetered[k].xy) < unmetered[k].z;
                }
                if (star) {
                    continue;
                }
#endif
                float mean = window(corner);
                if (mean > m) {
                    m = mean;
                    brightest = corner;
                }
            }
        }
    }
    float around = 0.25 * (window(brightest + vec2(-1.0, -1.0))
                                  + window(brightest + vec2(1.0, -1.0))
                                  + window(brightest + vec2(-1.0, 1.0))
                                  + window(brightest + vec2(1.0, 1.0)));
    float alone = (clamp(m / max(around, 1e-37), 1.0, 4.0) - 1.0) / 3.0;
    float on_discs = 0.0;
#ifdef DISCS
    ivec2 first = ivec2(brightest) - 1;
    vec4 cover = vec4(texelFetch(nearest, first, 0).g,
            texelFetch(nearest, first + ivec2(1, 0), 0).g,
            texelFetch(nearest, first + ivec2(0, 1), 0).g, texelFetch(nearest, first + 1, 0).g);
    if (max(max(cover.x, cover.y), max(cover.z, cover.w)) > 0.0) {
        alone = 0.0;
    }
    if (min(min(cover.x, cover.y), min(cover.z, cover.w)) > INSIDE) {
        on_discs = m;
    }
#endif
    m *= 1.0 + 3.0 * alone * alone;
    gl_FragColor = vec4(m, on_discs, 0.0, 0.0);
}
)glsl";
// Where the histogram's bins start, for its shader and the white point's alike: where the last
// white point centred them (ToneMath::histogram_log2_min(), which it wrote with itself), shifted
// into this frame's light, or `start_log2` before there was one
constexpr std::string_view histogram_window = R"glsl(
uniform sampler2D previous;   // 1x1: the last white point, and the log2 its bins start at
uniform float shift;          // log2 of the gain's change since (HdrRenderer::Frame::exposure_gain)
uniform float start_log2;

float histogram_log2_min() {
    vec2 last = texelFetch(previous, ivec2(0, 0), 0).rg;
    return last.r > 0.0 ? last.g + shift : start_log2;
}
)glsl";
// One point per block, added into the bin of its light's log2, of HISTOGRAM_BINS from
// 2^histogram_log2_min(): light beyond them counts in the first or the last, which the white point
// then moves towards. With DISCS, the blocks' light on discs instead, counted in the histogram's
// second channel.
constexpr std::string_view histogram_vertex_shader = R"glsl(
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
)glsl";
constexpr std::string_view histogram_fragment_shader = R"glsl(
void main() {
#ifdef DISCS
    gl_FragColor = vec4(0.0, 1.0, 0.0, 0.0);
#else
    gl_FragColor = vec4(1.0, 0.0, 0.0, 0.0);
#endif
}
)glsl";
// The auto white point, into a 1x1 target, followed in log space, with the log2 that the next
// histogram's bins start at, centred on it. A single fragment reads every bin, eight at a time and
// then four, so that their fetches overlap. With DISCS, it goes `disc_share` of the way (in log
// space) up to the white point of the light on discs, the histogram's second channel
// (ToneMath::white_with_discs()): a surface big enough to show its shading isn't overexposed for
// the sake of the points around it, which outnumber its blocks.
constexpr std::string_view white_fragment_shader = R"glsl(
uniform sampler2D histogram;
uniform float quantile;
uniform float min_white;      // bodies/px
uniform float adapt;          // 1 - exp(-frame time / adapt time)
uniform bool snap;            // first frame, resize
uniform float rescale;        // the previous white point's into this frame's light: the gain's
                              // change (HdrRenderer::Frame::exposure_gain)
#ifdef DISCS
uniform float disc_share;     // HdrRenderer::Frame::disc_white_share
#endif

float bin(int i, int channel) {
    return texelFetch(histogram, ivec2(i, 0), 0)[channel];
}

// Whether the white point is in bin i, of `count` blocks, searching from the top: the value with
// `target` blocks above it, interpolated in the bin in log2; else the blocks above take its count
bool white_in(int i, float count, float target, float log2_min, inout float above,
        inout float white) {
    if (count > 0.0 && above + count > target) {
        white = exp2(log2_min + (float(i) + 1.0 - (target - above) / count) / BINS_PER_OCTAVE);
        return true;
    }
    above += count;
    return false;
}

// The white point of a channel of the histogram: the value with (1 - quantile) of its blocks
// above it, interpolated in its bin in log2
float measured(float total, int channel) {
    float log2_min = histogram_log2_min();
    float target = (1.0 - quantile) * total;
    float above = 0.0;
    float white = min_white;
    for (int i = HISTOGRAM_BINS - 4; i >= 0; i -= 4) {
        vec4 counts = vec4(bin(i, channel), bin(i + 1, channel), bin(i + 2, channel),
                bin(i + 3, channel));
        if (white_in(i + 3, counts.w, target, log2_min, above, white)
                || white_in(i + 2, counts.z, target, log2_min, above, white)
                || white_in(i + 1, counts.y, target, log2_min, above, white)
                || white_in(i, counts.x, target, log2_min, above, white)) {
            break;
        }
    }
    return max(white, min_white);
}

float total(int channel) {
    float sum = 0.0;
    for (int i = 0; i < HISTOGRAM_BINS; i += 8) {
        sum += bin(i, channel) + bin(i + 1, channel) + bin(i + 2, channel) + bin(i + 3, channel)
               + bin(i + 4, channel) + bin(i + 5, channel) + bin(i + 6, channel)
               + bin(i + 7, channel);
    }
    return sum;
}

void main() {
    float blocks = total(0);
    float old = texelFetch(previous, ivec2(0, 0), 0).r * rescale;
    float w = old > 0.0 ? old : min_white;  // nothing visible: the white point stays
    if (blocks > 0.0) {
        float white = measured(blocks, 0);
#ifdef DISCS
        float disc_blocks = total(1);
        if (disc_blocks > 0.0) {
            white *= pow(max(measured(disc_blocks, 1) / white, 1.0), disc_share);
        }
#endif
        w = snap || !(old > 0.0) ? white : exp2(mix(log2(old), log2(white), adapt));
    }
    gl_FragColor = vec4(w, floor(log2(w)) - float(HISTOGRAM_BINS) / BINS_PER_OCTAVE / 2.0, 0.0,
            0.0);
}
)glsl";
// The image onto the window: an asinh stretch to the white point, the pixel's hue at full
// brightness turning white near it, or in Density mode the luminance through the colormap, and
// the selected bodies in the selection colour at full brightness. With world trails (WORLD), they
// go with the phosphor's trails, the brighter of each. With discs (DISCS), a pixel keeps its hue
// by as much as the nearest disc covers it: a disc is a surface, which turns white no more than a
// lit planet does when it sets the white point. It covers the grid as much as it is bright:
// entirely from the grid's own brightness up.
constexpr std::string_view tonemap_fragment_shader = R"glsl(
uniform sampler2D image;
uniform bool trails;                        // the image is the trails, see the trail pass
uniform float fade_time;                    // trails: seconds
#ifdef WORLD
uniform sampler2D world_trails;             // their light as shown, alpha the selection's share
#endif
#ifdef DISCS
uniform sampler2D nearest;                  // the nearest disc: coverage in g
#endif
uniform sampler2D highlights;               // this frame's light: alpha, the selection's coverage
uniform vec3 select_color;                  // display
uniform sampler2D exposure;
uniform float locked_white;
uniform float ev_scale;
uniform vec2 tone;  // the curve's softening (bodies/px), at most y of the white point
uniform float desaturation;                 // top share of the display range blended to white
uniform bool density;                       // Density mode
uniform vec3 density_stops[DENSITY_STOPS];  // display (sRGB-encoded) values
uniform bool bloom;
uniform sampler2D bloom_image;              // half resolution, smooth
uniform float bloom_strength;
uniform float frame;                        // frame counter, moves the dither
uniform float grid_level;                   // the grid's display level
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);

vec3 encode(vec3 c) {  // linear to sRGB
    return mix(12.92 * c, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}

float noise(vec2 p) {  // interleaved gradient noise, in [0, 1)
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

void main() {
    vec2 uv = gl_TexCoord[0].xy;
    vec4 pixel = texture2D(image, uv);
    vec3 c = pixel.rgb;
    float white = (locked_white > 0.0 ? locked_white
                                      : texelFetch(exposure, ivec2(0, 0), 0).r) / ev_scale;
    float beta = min(tone.x, max(white, 1e-30) * tone.y);
    float A = tone_asinh(max(white, 1e-30) / beta);
    float shown = 1.0;  // a trail's share of its display level, by its age
    bool selected = false;
    if (trails) {  // the light shown at that share, keeping its hue
        selected = pixel.a < 0.0;
        shown = max(0.0, 1.0 - (selected ? -1.0 - pixel.a : pixel.a) / fade_time);
        float I = dot(c, LUMA);
        c *= I > 0.0 ? beta * tone_sinh(min(tone_asinh(I / beta) / A, 1.0) * shown * A) / I : 0.0;
#ifdef WORLD
        vec4 kept = texture2D(world_trails, uv);
        c = max(c, kept.rgb);
        shown = selected ? max(shown, kept.a) : kept.a;
        selected = selected || kept.a > 0.0;
#endif
    }
    if (bloom) {
        c += bloom_strength * texture2D(bloom_image, uv).rgb;
    }
    float I = dot(c, LUMA);
    float d = I > 0.0 ? tone_asinh(I / beta) / A : 0.0;
    float level = min(d, 1.0);
    vec3 color = vec3(0.0);  // black stays black: no dither, no colormap
    if (selected || level > 0.0) {
        if (selected) {  // a selected body's trail
            color = select_color * shown;
        }
        else if (density) {
            float x = level * float(DENSITY_STOPS - 1);
            int k = min(int(x), DENSITY_STOPS - 2);
            color = mix(density_stops[k], density_stops[k + 1], x - float(k));
        }
        else {  // the hue at full brightness, scaled; near white, towards white
            vec3 hue = encode(c / max(c.r, max(c.g, c.b)));
            float whiten = clamp((d - (1.0 - desaturation)) / desaturation, 0.0, 1.0);
#ifdef DISCS
            whiten *= 1.0 - texture2D(nearest, uv).g;
#endif
            color = mix(hue * level, vec3(level), whiten);
        }
        // Triangular dither of one 8-bit step against banding
        vec2 p = gl_FragCoord.xy + 5.588238 * frame;
        color += (noise(p) + noise(p + vec2(47.0, 17.0)) - 1.0) / 255.0;
    }
    color = mix(color, select_color,
            min(texture2D(highlights, uv).a * SELECT_COVERAGE_GAIN, 1.0));
    gl_FragColor = vec4(color, clamp(max(color.r, max(color.g, color.b)) / grid_level, 0.0, 1.0));
}
)glsl";

// Bloom, into the first, half-size level: the image's 4x4 box average around each of its pixels,
// 4 bilinear taps at the centres of its quarters (the image is filtered smoothly for this pass),
// weighted by a soft threshold relative to the shown white point. The weight is that of the
// brightest of the nine boxes around, its own and its neighbours': a body's splat (2x2 pixels at
// the body size of 1 px) is whole in one of the boxes near those that hold some of it, wherever it
// is on the pixels, so every box takes the share of its light that the whole body's calls for, and
// its glow is the same wherever it is. Each box by its own light, a body far above the cap filled
// four boxes or nine by where it sat, and glowed 9/4 as much in the one place as in the other: it
// pulsed as it moved.
constexpr std::string_view bloom_prefilter_fragment_shader = R"glsl(
uniform sampler2D image;
uniform vec2 image_texel;  // in texture coordinates
uniform sampler2D exposure;
uniform float locked_white;
uniform float ev_scale;
uniform float threshold;  // of the white point
uniform float knee;       // over which the weight rises to 1
uniform float cap;        // the most light it takes, over the white point
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);

void main() {
    // Half-size pixel x's first quarter is centred at 2x, between image pixels 2x - 1 and 2x: the
    // quarters of the nine boxes are centred at 2x - 2 to 2x + 4
    // (Taps at level 0: a texture without mipmaps, and derivatives undefined past the return)
    vec2 uv = (floor(gl_FragCoord.xy) * 2.0 - 2.0) * image_texel;
    vec3 own[4];
    for (int k = 0; k < 4; k++) {
        own[k] = textureLod(image, uv + vec2(2.0 + 2.0 * float(k % 2), 2.0 + 2.0 * float(k / 2))
                                               * image_texel,
                0.0).rgb;
    }
    vec3 c = (own[0] + own[1] + own[2] + own[3]) * 0.25;
    if (!(dot(c, LUMA) > 0.0)) {  // nothing to glow, whatever the weight: most of a dark view
        gl_FragColor = vec4(0.0);
        return;
    }
    float light[16];
    for (int j = 0; j < 4; j++) {
        for (int i = 0; i < 4; i++) {
            bool inside = i >= 1 && i <= 2 && j >= 1 && j <= 2;
            light[4 * j + i] = dot(inside ? own[2 * (j - 1) + i - 1]
                                          : textureLod(image, uv + 2.0 * vec2(i, j) * image_texel,
                                                    0.0).rgb,
                    LUMA);
        }
    }
    float brightest = 0.0;
    for (int j = 0; j < 3; j++) {
        for (int i = 0; i < 3; i++) {
            brightest = max(brightest, light[4 * j + i] + light[4 * j + i + 1]
                                               + light[4 * j + i + 4] + light[4 * j + i + 5]);
        }
    }
    float white = (locked_white > 0.0 ? locked_white
                                      : texelFetch(exposure, ivec2(0, 0), 0).r) / ev_scale;
    float I = 0.25 * brightest / max(white, 1e-30);  // over the white point
    float k = clamp((I - threshold) / knee, 0.0, 1.0);
    // At most `cap` times the white point, hue kept: a star 1e9 times it, unmetered in a lit
    // scene, had flooded every level, a square of white across its planets
    gl_FragColor = vec4(c * (k * k * min(1.0, cap / max(I, 1e-30))), 0.0);
}
)glsl";
// The next smaller level: Jimenez's 13 taps ("Next Generation Post Processing in Call of Duty:
// Advanced Warfare", SIGGRAPH 2014), bilinear, which keep a single bright pixel from flickering
constexpr std::string_view bloom_down_fragment_shader = R"glsl(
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
)glsl";
// A smaller level blurred by a 3x3 tent, added into the next larger one
constexpr std::string_view bloom_up_fragment_shader = R"glsl(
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
)glsl";

// A line drawn over the image (draw_lines()), in its vertices' colours: behind the nearest disc at
// a pixel, it is hidden by as much as the disc covers the pixel. Its depth there, from the code
// its ends carry, which varies linearly along it on screen: in perspective d_t over the depth
// along the view's axis, which the pixel's line of sight makes a distance from the eye, as the
// discs' depths are; in orthographic the depth behind the discs' front plane over d_t, in front of
// which nothing is hidden.
constexpr std::string_view line_vertex_shader = R"glsl(
out vec4 line_color;
out float line_depth;
out vec2 window_px;   // the pixel's centre, y down

void main() {
    gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;
    line_color = gl_Color;
    line_depth = gl_MultiTexCoord0.x;
    window_px = gl_Vertex.xy;
}
)glsl";
constexpr std::string_view line_fragment_shader = R"glsl(
uniform sampler2D nearest;  // the nearest disc: its depth, coverage and index
uniform vec4 view;          // where the view's axis meets the window, the focal length, and 1 in
                            // orthographic
in vec4 line_color;
in float line_depth;
in vec2 window_px;

void main() {
    vec4 front = texelFetch(nearest, ivec2(gl_FragCoord.xy), 0);
    float alpha = line_color.a;
    if (front.g > 0.0) {
        float ratio = view.w > 0.0 ? line_depth
                                   : length(vec3((window_px - view.xy) / view.z, 1.0)) / line_depth;
        if (ratio > 0.0 && 2.0 * log2(ratio) > front.r) {
            alpha *= 1.0 - front.g;
        }
    }
    gl_FragColor = vec4(line_color.rgb, alpha);
}
)glsl";

// The tone curve's asinh and its inverse's sinh, which every shader gets. GLSL's lose everything
// to cancellation at small arguments (NVIDIA's asinh is 0 below about 1e-7): a white point that
// far below the curve's softening, as a disc's surface near the eye has, made the curve 0 / 0,
// whose NaN min() took as 1, saturating every pixel with a trace of light (bloom's coarse levels
// in 32-px blocks). Below 1e-2 their series' first two terms, within 1e-9 of them.
constexpr std::string_view tone_functions = R"glsl(
float tone_asinh(float x) {
    return abs(x) < 1e-2 ? x * (1.0 - x * x / 6.0) : asinh(x);
}

float tone_sinh(float x) {
    return abs(x) < 1e-2 ? x * (1.0 + x * x / 6.0) : sinh(x);
}
)glsl";

// A shader's source: GLSL 1.50 (OpenGL 3.2, for the geometry shader) with the compatibility
// profile's built-ins, which SFML's drawing feeds, the constants it shares with Constants.hpp,
// `defines`, then `body`
std::string shader_source(std::string_view body, std::string_view defines = "") {
    using namespace Constants::Graphics;
    return fmt::format("#version 150 compatibility\n"
                       "{}"
                       "#define MAX_RENDER_GROUPS {}\n"
                       "#define MAX_RAMP_STOPS {}\n"
                       "#define DENSITY_STOPS {}\n"
                       "#define BLOCK {}\n"
                       "#define HISTOGRAM_BINS {}\n"
                       "#define BINS_PER_OCTAVE {:.6f}\n"
                       "#define SELECT_COVERAGE_GAIN {:.6f}\n"
                       "#define TRAIL_TAKEOVER_MIN {:.6f}\n"
                       "#define TRAIL_HUE_TOLERANCE {:.6f}\n"
                       "#define CUE_SIZE_NEUTRAL {:.1f}\n"
                       "#define CUE_SIZE_STEPS_PER_OCTAVE {:.6f}\n"
                       "#define CUE_DEPTH_LOG2_MAX {:.6f}\n"
                       "#define SELECT_RIM_PX {:.6f}\n"
                       "#define LIGHTS_MAX {}\n"
                       "#define UNMETERED_MAX {}\n"
                       "#define DISC_SHADOWS {}\n"
                       "#define RING_BINS {}\n"
                       "#define RING_MU_MIN {:.9e}\n"
                       "#define PI 3.14159265\n",
                   defines, MAX_RENDER_GROUPS, MAX_RAMP_STOPS, std::size(DENSITY_STOPS),
                   EXPOSURE_BLOCK_PX, EXPOSURE_HISTOGRAM_BINS, EXPOSURE_BINS_PER_OCTAVE,
                   SELECT_COVERAGE_GAIN, TRAIL_TAKEOVER_MIN, TRAIL_HUE_TOLERANCE, static_cast<float>(Cue::SIZE_NEUTRAL),
                   CUE_SIZE_STEPS_PER_OCTAVE,
                   Cue::depth_log2_max(), DISC_SELECT_RIM_PX, Lighting::LIGHTS_MAX,
                   Lighting::UNMETERED_MAX, Disc::DATA_TEXELS + 1, RING_BINS, RING_MU_MIN)
           + std::string(tone_functions) + std::string(body);
}

// A ramp's stops as the deposit shader takes them: linear, padded to MAX_RAMP_STOPS
std::vector<sf::Glsl::Vec3> linear_stops(std::span<const sf::Color> stops) {
    std::vector<sf::Glsl::Vec3> linear(Constants::Graphics::MAX_RAMP_STOPS);
    std::transform(stops.begin(), stops.end(), linear.begin(), [](sf::Color color) {
        return Colors::to_linear(color);
    });
    return linear;
}

// Light adds up. Not sf::BlendAdd, which multiplies by the source's alpha: deposits have none.
const sf::BlendMode additive(sf::BlendMode::Factor::One, sf::BlendMode::Factor::One);
// Trail segments keep the brightest light: trails that cross don't add up
const sf::BlendMode brightest(sf::BlendMode::Factor::One, sf::BlendMode::Factor::One,
        sf::BlendMode::Equation::Max);
// The tone-mapped image over the window, as much as its alpha covers it, keeping the window's alpha
const sf::BlendMode over(sf::BlendMode::Factor::One, sf::BlendMode::Factor::OneMinusSrcAlpha,
        sf::BlendMode::Equation::Add, sf::BlendMode::Factor::Zero, sf::BlendMode::Factor::One,
        sf::BlendMode::Equation::Add);

// `shader` drawn without blending
sf::RenderStates replacing(const sf::Shader& shader) {
    sf::RenderStates states(sf::BlendNone);
    states.shader = &shader;
    return states;
}

// write_velocities()'s speeds. No sf::Vector3::length() in these loops: it isn't inline, and
// unless LTO inlines it, the loop calls it for every body (scalar: 3.7 ms at 1M bodies).
void fill_speeds(const sf::Vector3<double>* velocities, sf::Vector3<double> reference,
        sf::Vertex* vertices, uint64_t n) {
    for (uint64_t i = 0; i < n; i++) {
        const sf::Vector3<double> v = velocities[i] - reference;
        vertices[i].texCoords.x = static_cast<float>(std::sqrt(v.dot(v)));
    }
}

// write_velocities()'s velocities along the lines of sight of a projection of kind K, from its
// origin only FROM_ORIGIN (see Projection::origin)
template <Projection::Kind K, bool FROM_ORIGIN>
void fill_receding(const Projection& projection, const sf::Vector3<double>* positions,
        const sf::Vector3<double>* velocities, sf::Vector3<double> reference,
        sf::Vertex* vertices, uint64_t n) {
    const sf::Vector3<double> origin = projection.origin, eye = projection.eye,
                              forward = projection.forward;
    for (uint64_t i = 0; i < n; i++) {
        const sf::Vector3<double> v = velocities[i] - reference;
        double receding = v.dot(forward);
        if constexpr (K == Projection::Kind::PERSPECTIVE) {  // Projection::line_of_sight()
            const sf::Vector3<double> offset =
                    FROM_ORIGIN ? (positions[i] - origin) - eye : positions[i] - eye;
            receding = v.dot(offset)
                       / std::sqrt(std::max(offset.dot(offset),
                               std::numeric_limits<double>::min()));
        }
        vertices[i].texCoords.y = static_cast<float>(receding);
    }
}
}  // namespace


void write_velocities(sf::VertexArray& bodies, const Projection& projection,
        const sf::Vector3<double>* positions, const sf::Vector3<double>* velocities,
        sf::Vector3<double> reference, bool line_of_sight) {
    using Kind = Projection::Kind;
    const uint64_t n = bodies.getVertexCount();
    if (n == 0) {
        return;
    }
    if (!line_of_sight) {
        fill_speeds(velocities, reference, &bodies[0], n);
    }
    else if (projection.kind == Kind::ORTHOGRAPHIC) {
        fill_receding<Kind::ORTHOGRAPHIC, false>(projection, positions, velocities, reference,
                &bodies[0], n);
    }
    else if (projection.origin != sf::Vector3<double>()) {
        fill_receding<Kind::PERSPECTIVE, true>(projection, positions, velocities, reference,
                &bodies[0], n);
    }
    else {
        fill_receding<Kind::PERSPECTIVE, false>(projection, positions, velocities, reference,
                &bodies[0], n);
    }
}


void append_trail_segments(const sf::VertexArray& bodies,
        const std::array<uint8_t, 256>& group_visible, std::vector<sf::Vector2f>& previous,
        sf::VertexArray& segments) {
    using namespace Constants::Graphics;
    assert(previous.size() == bodies.getVertexCount());
    // NaN and infinities fail too
    const auto guarded = [](sf::Vector2f pos) {
        return std::abs(pos.x) <= SEGMENT_GUARD_PX && std::abs(pos.y) <= SEGMENT_GUARD_PX;
    };
    for (size_t i = 0; i < previous.size(); i++) {
        const sf::Vertex& vertex = bodies[i];
        const sf::Vector2f from = previous[i];
        previous[i] = vertex.position;
        const float length_squared = (vertex.position - from).lengthSquared();
        if (group_visible[BodyVertex::group(vertex)] && !BodyVertex::disc(vertex) && guarded(from)
                && guarded(vertex.position) && length_squared >= SEGMENT_MIN_PX * SEGMENT_MIN_PX
                && length_squared <= SEGMENT_MAX_PX * SEGMENT_MAX_PX) {
            segments.append({from, vertex.color, vertex.texCoords});
            segments.append(vertex);
        }
    }
}


std::optional<float> velocity_quantile(const sf::VertexArray& bodies,
        const std::vector<uint8_t>& group_visible, sf::Vector2f window_size, bool line_of_sight,
        std::vector<float>& samples) {
    using namespace Constants::Graphics;
    const uint64_t n = bodies.getVertexCount();
    const uint64_t count = std::min<uint64_t>(n, VELOCITY_SCALE_SAMPLES);
    samples.clear();
    for (uint64_t k = 0; k < count; k++) {
        const sf::Vertex& vertex = bodies[k * n / count];
        const sf::Vector2f pos = vertex.position;
        if (group_visible[BodyVertex::group(vertex)] && pos.x >= 0.f && pos.y >= 0.f
                && pos.x < window_size.x && pos.y < window_size.y) {
            const float v = std::abs(line_of_sight ? vertex.texCoords.y : vertex.texCoords.x);
            if (std::isfinite(v)) {
                samples.push_back(v);
            }
        }
    }
    // Systems of fewer bodies (three suns) need all of them
    if (samples.empty() || samples.size() < std::min<uint64_t>(count, VELOCITY_SCALE_MIN_SAMPLES)) {
        return std::nullopt;
    }
    return ToneMath::quantile(samples, VELOCITY_SCALE_QUANTILE);
}


HdrRenderer::HdrRenderer(sf::Vector2u size) {
    using namespace Constants::Graphics;
    if (!sf::Shader::isGeometryAvailable()) {
        throw std::runtime_error("HDR rendering needs OpenGL 3.2 (geometry shaders)");
    }
    glEnable(GL_PROGRAM_POINT_SIZE);
    glEnable(GL_POINT_SPRITE);  // gl_PointCoord is undefined without it (compatibility profile)
    // The deposit, segment and world shaders: plain, VELOCITY, DISCS and both
    const auto load_light = [](std::array<sf::Shader*, 4> shaders, std::string_view kind,
                                    std::string_view fragment, std::string_view geometry) {
        for (size_t k = 0; k < shaders.size(); k++) {
            const std::string defines = std::string(kind) + (k % 2 ? "#define VELOCITY\n" : "")
                                        + (k >= 2 ? "#define DISCS\n" : "");
            const std::string vertex = shader_source(deposit_vertex_shader, defines);
            if (!(geometry.empty()
                                ? shaders[k]->loadFromMemory(vertex,
                                          shader_source(fragment, defines))
                                : shaders[k]->loadFromMemory(vertex,
                                          shader_source(geometry, defines),
                                          shader_source(fragment, defines)))) {
                return false;
            }
        }
        return true;
    };
    // The exposure's shaders: the blocks' light, but for a lit scene's stars (UNMETERED), with
    // the light on discs (DISCS), and both; the histogram and the white point, of all the light
    // and with the discs' own (DISCS)
    const auto load_exposure = [this] {
        for (size_t k = 0; k < reduce_shaders.size(); k++) {
            const std::string defines = std::string(k % 2 ? "#define UNMETERED\n" : "")
                                        + (k >= 2 ? "#define DISCS\n" : "");
            if (!reduce_shaders[k].loadFromMemory(shader_source(reduce_fragment_shader, defines),
                        sf::Shader::Type::Fragment)) {
                return false;
            }
        }
        for (size_t k = 0; k < histogram_shaders.size(); k++) {
            const std::string_view defines = k ? "#define DISCS\n" : "";
            if (!histogram_shaders[k].loadFromMemory(
                        shader_source(std::string(histogram_window)
                                      + std::string(histogram_vertex_shader),
                                defines),
                        shader_source(histogram_fragment_shader, defines))
                    || !white_shaders[k].loadFromMemory(
                            shader_source(std::string(histogram_window)
                                          + std::string(white_fragment_shader),
                                    defines),
                            sf::Shader::Type::Fragment)) {
                return false;
            }
        }
        return true;
    };
    const std::string_view world = "#define WORLD\n";
    const std::string disc_vertex = shader_source(deposit_vertex_shader, "#define DISC\n");
    if (!load_light({&deposit_shader, &velocity_deposit_shader, &occluded_deposit_shader,
                            &occluded_velocity_deposit_shader},
                "", deposit_fragment_shader, "")
            || !load_light({&segment_shader, &velocity_segment_shader, &occluded_segment_shader,
                               &occluded_velocity_segment_shader},
                    "", segment_fragment_shader, segment_geometry_shader)
            || !load_light({&world_shader, &velocity_world_shader, &occluded_world_shader,
                               &occluded_velocity_world_shader},
                    world, segment_fragment_shader, segment_geometry_shader)
            || !disc_shader.loadFromMemory(disc_vertex, shader_source(disc_fragment_shader))
            || !velocity_disc_shader.loadFromMemory(
                    shader_source(deposit_vertex_shader, "#define DISC\n#define VELOCITY\n"),
                    shader_source(disc_fragment_shader))
            || !sweep_shader.loadFromMemory(
                    shader_source(deposit_vertex_shader, "#define DISC\n#define SWEEP\n"),
                    shader_source(disc_fragment_shader, "#define SWEEP\n"))
            || !velocity_sweep_shader.loadFromMemory(shader_source(deposit_vertex_shader,
                                                             "#define DISC\n#define SWEEP\n"
                                                             "#define VELOCITY\n"),
                    shader_source(disc_fragment_shader, "#define SWEEP\n"))
            || !disc_depth_shader.loadFromMemory(disc_vertex,
                    shader_source(disc_fragment_shader, "#define DISC_DEPTH\n"))
            || !trail_shader.loadFromMemory(shader_source(trail_fragment_shader),
                    sf::Shader::Type::Fragment)
            || !load_exposure()
            || !tonemap_shaders[0].loadFromMemory(shader_source(tonemap_fragment_shader),
                    sf::Shader::Type::Fragment)
            || !tonemap_shaders[1].loadFromMemory(shader_source(tonemap_fragment_shader, world),
                    sf::Shader::Type::Fragment)
            || !tonemap_shaders[2].loadFromMemory(
                    shader_source(tonemap_fragment_shader, "#define DISCS\n"),
                    sf::Shader::Type::Fragment)
            || !tonemap_shaders[3].loadFromMemory(
                    shader_source(tonemap_fragment_shader, "#define WORLD\n#define DISCS\n"),
                    sf::Shader::Type::Fragment)
            || !bloom_prefilter_shader.loadFromMemory(
                    shader_source(bloom_prefilter_fragment_shader), sf::Shader::Type::Fragment)
            || !bloom_down_shader.loadFromMemory(shader_source(bloom_down_fragment_shader),
                    sf::Shader::Type::Fragment)
            || !bloom_up_shader.loadFromMemory(shader_source(bloom_up_fragment_shader),
                    sf::Shader::Type::Fragment)
            || !line_shader.loadFromMemory(shader_source(line_vertex_shader),
                    shader_source(line_fragment_shader))) {
        throw std::runtime_error("Failed to load the renderer's shaders");
    }
    resize_float_target(histogram, {EXPOSURE_HISTOGRAM_BINS, 1});
    for (sf::RenderTexture& target : exposure) {
        resize_float_target(target, {1, 1});
    }
    resize(size);

    set_groups({});
    const sf::Glsl::Vec3 select_color = Colors::unit_luminance(Colors::to_linear(SELECT_COLOR));
    for (sf::Shader* shader : light_shaders()) {
        if (shader != &disc_shader && shader != &velocity_disc_shader && shader != &sweep_shader
                && shader != &velocity_sweep_shader
                && shader != &disc_depth_shader) {  // discs keep their colours
            shader->setUniform("select_color", select_color);
        }
    }
    const auto speed_stops = linear_stops(SPEED_STOPS);
    const auto doppler_stops = linear_stops(DOPPLER_STOPS);
    for (sf::Shader* shader : {&velocity_deposit_shader, &occluded_velocity_deposit_shader,
                 &velocity_segment_shader, &occluded_velocity_segment_shader,
                 &velocity_world_shader, &occluded_velocity_world_shader, &velocity_disc_shader,
                 &velocity_sweep_shader}) {
        shader->setUniformArray("speed_stops", speed_stops.data(), speed_stops.size());
        shader->setUniform("speed_stop_count", static_cast<int>(std::size(SPEED_STOPS)));
        shader->setUniformArray("doppler_stops", doppler_stops.data(), doppler_stops.size());
        shader->setUniform("doppler_stop_count", static_cast<int>(std::size(DOPPLER_STOPS)));
    }
    trail_shader.setUniform("trails", sf::Shader::CurrentTexture);
    trail_shader.setUniform("deposits", deposits.getTexture());
    trail_shader.setUniform("swept", swept.getTexture());
    for (sf::Shader* shader : {&segment_shader, &velocity_segment_shader,
                 &occluded_segment_shader, &occluded_velocity_segment_shader}) {
        shader->setUniform("deposits", deposits.getTexture());
    }
    for (sf::Shader* shader : {&occluded_deposit_shader, &occluded_velocity_deposit_shader,
                 &occluded_segment_shader, &occluded_velocity_segment_shader,
                 &occluded_world_shader, &occluded_velocity_world_shader, &disc_shader,
                 &velocity_disc_shader, &sweep_shader, &velocity_sweep_shader}) {
        shader->setUniform("nearest", nearest_discs.getTexture());
    }
    for (sf::Shader* shader : {&disc_shader, &velocity_disc_shader, &sweep_shader,
                 &velocity_sweep_shader, &disc_depth_shader}) {
        shader->setUniform("disc_data", disc_data);
    }
    set_rings(std::vector<float>(4 * RING_BINS));
    for (sf::Shader* shader : {&disc_shader, &velocity_disc_shader}) {
        shader->setUniform("rings", ring_data);
    }
    for (sf::Shader* shader : {&reduce_shaders[2], &reduce_shaders[3], &line_shader}) {
        shader->setUniform("nearest", nearest_discs.getTexture());
    }
    for (size_t k = 0; k < histogram_shaders.size(); k++) {
        histogram_shaders[k].setUniform("blocks", blocks.getTexture());
        white_shaders[k].setUniform("histogram", histogram.getTexture());
        white_shaders[k].setUniform("rescale", 1.f);
        for (sf::Shader* shader : {&histogram_shaders[k], &white_shaders[k]}) {
            shader->setUniform("shift", 0.f);
        }
    }
    std::vector<sf::Glsl::Vec3> density_stops;
    for (const sf::Color color : DENSITY_STOPS) {
        density_stops.emplace_back(color.r / 255.f, color.g / 255.f, color.b / 255.f);
    }
    // The grid's display level: its lines' grey over the black background
    const float grid_level =
            GRID_COLOR.a / 255.f * std::max({GRID_COLOR.r, GRID_COLOR.g, GRID_COLOR.b}) / 255.f;
    for (size_t k = 0; k < tonemap_shaders.size(); k++) {
        sf::Shader* shader = &tonemap_shaders[k];
        if (k % 2) {
            shader->setUniform("world_trails", world_trails.getTexture());
        }
        if (k >= 2) {
            shader->setUniform("nearest", nearest_discs.getTexture());
        }
        shader->setUniform("image", sf::Shader::CurrentTexture);
        shader->setUniform("highlights", deposits.getTexture());
        shader->setUniform("select_color", sf::Glsl::Vec3(SELECT_COLOR.r / 255.f,
                                                   SELECT_COLOR.g / 255.f, SELECT_COLOR.b / 255.f));
        shader->setUniform("desaturation", HIGHLIGHT_DESATURATION);
        shader->setUniformArray("density_stops", density_stops.data(), density_stops.size());
        shader->setUniform("bloom_image", bloom_levels[0].getTexture());
        shader->setUniform("bloom_strength", BLOOM_STRENGTH);
        shader->setUniform("grid_level", grid_level);
    }
    bloom_prefilter_shader.setUniform("threshold", BLOOM_THRESHOLD);
    bloom_prefilter_shader.setUniform("cap", BLOOM_CAP);
    bloom_prefilter_shader.setUniform("knee", BLOOM_KNEE);
}

void HdrRenderer::resize(sf::Vector2u size) {
    using Constants::Graphics::EXPOSURE_BLOCK_PX;
    if (size.x == 0 || size.y == 0) {
        return;
    }
    resize_float_target(deposits, size);
    resize_float_target(swept, size);
    for (sf::RenderTexture& target : trails) {
        resize_float_target(target, size);
    }
    resize_float_target(world_trails, size, 24);
    // SFML sets a target's GL states anew at its first draw, which would turn off the depth test
    // that draw_world_trails() enables: set them now
    world_trails.resetGLStates();
    const sf::Vector2u block_count((size.x + EXPOSURE_BLOCK_PX - 1) / EXPOSURE_BLOCK_PX,
            (size.y + EXPOSURE_BLOCK_PX - 1) / EXPOSURE_BLOCK_PX);
    resize_float_target(blocks, block_count);
    block_points.resize(block_count.x * block_count.y);
    sf::Vector2u level_size = size;
    for (sf::RenderTexture& level : bloom_levels) {
        level_size = {(level_size.x + 1) / 2, (level_size.y + 1) / 2};
        resize_float_target(level, level_size);
        level.setSmooth(true);  // sampled bilinearly
    }
    reset_trails();
    snap_exposure = true;
    discs_shown = false;  // nearest_discs is of the old size until discs are drawn again
}

void HdrRenderer::reset_trails() {
    trails_cleared = true;
}

void HdrRenderer::set_groups(std::span<const RenderGroup> groups) {
    const std::vector<sf::Glsl::Vec4> table = style_table(groups);
    for (sf::Shader* shader : light_shaders()) {
        shader->setUniformArray("group_style", table.data(), table.size());
    }
    for (size_t k = 0; k < group_drawn.size(); k++) {
        group_drawn[k] = k < groups.size() && groups[k].visible && groups[k].brightness > 0.f;
    }
}

void HdrRenderer::render(const sf::VertexArray& bodies, const Frame& frame,
        const sf::VertexArray& world_segments, const Disc::Batch& discs) {
    using ColorMode = Config::Graphics::ColorMode;
    using namespace Constants::Graphics;
    const float ev_scale = static_cast<float>(std::exp2(frame.exposure_ev));
    const bool velocities =
            frame.color_mode == ColorMode::SPEED || frame.color_mode == ColorMode::DOPPLER;
    const bool occluded = discs.size() > 0;
    sf::Shader& point_shader = occluded ? velocities ? occluded_velocity_deposit_shader
                                                     : occluded_deposit_shader
                               : velocities ? velocity_deposit_shader
                                            : deposit_shader;
    sf::Shader& line_shader = occluded ? velocities ? occluded_velocity_segment_shader
                                                    : occluded_segment_shader
                              : velocities ? velocity_segment_shader
                                           : segment_shader;
    sf::Shader& light_disc_shader = velocities ? velocity_disc_shader : disc_shader;
    trail_shader.setUniform("tone", ToneMath::softening(frame.stretch, frame.exposure_gain));
    // A tent of 2x2 pixels for bodies 1 px wide, else a disc
    const bool tent = frame.body_diameter_px <= 1;
    for (sf::Shader* s : {&point_shader, &line_shader}) {
        s->setUniform("color_mode", static_cast<int>(frame.color_mode));
        if (velocities) {
            s->setUniform("velocity_scale",
                    std::max(frame.velocity_scale, static_cast<float>(VELOCITY_SCALE_MIN)));
        }
        s->setUniform("kernel", tent ? 1 : 2);
        s->setUniform("body_diameter", static_cast<float>(frame.body_diameter_px));
        s->setUniform("depth_cue", frame.depth_cue);
    }
    if (occluded) {
        upload_discs(bodies, discs, frame);
        draw_disc_depths(discs);
        light_disc_shader.setUniform("color_mode", static_cast<int>(frame.color_mode));
        if (velocities) {
            light_disc_shader.setUniform("velocity_scale",
                    std::max(frame.velocity_scale, static_cast<float>(VELOCITY_SCALE_MIN)));
        }
        light_disc_shader.setUniform("depth_cue", frame.depth_cue);
        set_lights(light_disc_shader, frame);
    }
    sf::RenderStates deposit_states(additive);
    deposits.clear(sf::Color::Transparent);
    if (occluded) {
        deposit_states.shader = &light_disc_shader;
        deposits.draw(discs.quads, deposit_states);
    }
    deposit_states.shader = &point_shader;
    deposits.draw(bodies, deposit_states);
    deposits.display();
    // This frame's light, trails aside, sets the exposure and glows: both sample it smoothly,
    // the other passes 1:1
    deposits.setSmooth(true);
    measure_exposure(frame, occluded);
    const float locked_white = frame.locked_white.value_or(0.f);
    if (frame.bloom) {
        draw_bloom(locked_white, ev_scale);
    }
    deposits.setSmooth(false);

    image = &deposits;
    update_segments(bodies, frame);
    bool world = false;
    if (frame.trails_fade_s > 0.0) {
        swept.clear(sf::Color::Transparent);
        if (segments.getVertexCount() > 0) {
            line_shader.setUniform("target_size",
                    sf::Glsl::Vec2(sf::Vector2f(deposits.getSize())));
            line_shader.setUniform("carries", !tent);
            line_shader.setUniform("old_trails", trails[trail_index].getTexture());
            sf::RenderStates segment_states(brightest);
            segment_states.shader = &line_shader;
            swept.draw(segments, segment_states);
        }
        if (occluded) {
            sf::Shader& disc_sweep_shader = velocities ? velocity_sweep_shader : sweep_shader;
            disc_sweep_shader.setUniform("color_mode", static_cast<int>(frame.color_mode));
            if (velocities) {
                disc_sweep_shader.setUniform("velocity_scale",
                        std::max(frame.velocity_scale, static_cast<float>(VELOCITY_SCALE_MIN)));
            }
            disc_sweep_shader.setUniform("depth_cue", frame.depth_cue);
            set_lights(disc_sweep_shader, frame);
            sf::RenderStates sweep_states(brightest);
            sweep_states.shader = &disc_sweep_shader;
            swept.draw(discs.quads, sweep_states);
        }
        swept.display();
        draw_trails(frame, ev_scale);
        world = world_segments.getVertexCount() > 0;
        if (world) {
            draw_world_trails(world_segments, frame, ev_scale, occluded);
        }
    }
    else {
        trails_shown = false;
    }
    // The tonemap with world trails only while they show, with discs while they do: the others
    // are as they were without them
    tonemap = &tonemap_shaders[(world ? 1 : 0) + (occluded ? 2 : 0)];
    tonemap->setUniform("tone", ToneMath::softening(frame.stretch, frame.exposure_gain));
    tonemap->setUniform("trails", image != &deposits);
    tonemap->setUniform("fade_time", static_cast<float>(frame.trails_fade_s));
    tonemap->setUniform("bloom", frame.bloom);
    tonemap->setUniform("exposure", exposure[exposure_index].getTexture());
    tonemap->setUniform("locked_white", locked_white);
    tonemap->setUniform("ev_scale", ev_scale);
    tonemap->setUniform("density", frame.color_mode == ColorMode::DENSITY);
    tonemap->setUniform("frame", static_cast<float>(frame_count++ % 1024));
    discs_shown = occluded;
}

const sf::Texture* HdrRenderer::disc_cover() const {
    return discs_shown ? &nearest_discs.getTexture() : nullptr;
}

void HdrRenderer::present(sf::RenderTarget& window) {
    if (!tonemap) {
        return;  // no frame rendered yet
    }
    sf::RenderStates tonemap_states(over);
    tonemap_states.shader = tonemap;
    window.draw(sf::Sprite(image->getTexture()), tonemap_states);
}

void HdrRenderer::draw(sf::RenderTarget& window, const sf::VertexArray& bodies,
        const Frame& frame, const sf::VertexArray& world_segments, const Disc::Batch& discs) {
    render(bodies, frame, world_segments, discs);
    present(window);
}

// Without discs in the frame, plain lines: nothing hides them
void HdrRenderer::draw_lines(sf::RenderTarget& window, const sf::VertexArray& lines,
        const Projection& projection) {
    if (lines.getVertexCount() == 0) {
        return;
    }
    if (!discs_shown) {
        window.draw(lines);
        return;
    }
    line_shader.setUniform("view",
            sf::Glsl::Vec4(static_cast<float>(projection.axis_px.x),
                    static_cast<float>(projection.axis_px.y),
                    static_cast<float>(projection.scale),
                    projection.kind == Projection::Kind::ORTHOGRAPHIC ? 1.f : 0.f));
    sf::RenderStates states;
    states.shader = &line_shader;
    window.draw(lines, states);
}

void HdrRenderer::draw(sf::RenderTarget& window, const sf::VertexArray& bodies,
        const Frame& frame, const sf::VertexArray& world_segments) {
    static const Disc::Batch none;
    draw(window, bodies, frame, world_segments, none);
}

void HdrRenderer::draw(sf::RenderTarget& window, const sf::VertexArray& bodies,
        const Frame& frame) {
    static const sf::VertexArray none;
    draw(window, bodies, frame, none);
}

// The discs' data for their shaders, a row each: their Disc::Batch::data, and where their bodies
// were last frame and are now, while trails run and draw segments (update_segments(), which comes
// after: `previous` is still the last frame's), for their sweeps; else, as for a body that moved
// less than a pixel or more than SEGMENT_MAX_PX, where they are twice: no sweep. Then their
// shadows, if the batch has them (a lit scene's).
void HdrRenderer::upload_discs(const sf::VertexArray& bodies, const Disc::Batch& discs,
        const Frame& frame) {
    using namespace Constants::Graphics;
    static_assert(sizeof(sf::Glsl::Vec4) == 4 * sizeof(float));
    const bool sweeping = frame.trails_fade_s > 0.0 && !frame.paused && !trails_cleared
                          && previous_valid && previous.size() == bodies.getVertexCount();
    // As append_trail_segments() takes them: NaN and infinities fail too
    const auto guarded = [](sf::Vector2f pos) {
        return std::abs(pos.x) <= SEGMENT_GUARD_PX && std::abs(pos.y) <= SEGMENT_GUARD_PX;
    };
    const bool shadows = discs.shadows.size() == size_t{discs.size()} * Shadow::DISC_TEXELS;
    disc_texels.clear();
    for (uint32_t k = 0; k < discs.size(); k++) {
        const auto first = discs.data.begin() + k * Disc::DATA_TEXELS;
        disc_texels.insert(disc_texels.end(), first, first + Disc::DATA_TEXELS);
        const sf::Vector2f now = bodies[discs.indices[k]].position;
        sf::Vector2f then = sweeping ? previous[discs.indices[k]] : now;
        const float length = (now - then).length();
        if (!(length >= SEGMENT_MIN_PX && length <= SEGMENT_MAX_PX && guarded(then)
                    && guarded(now))) {
            then = now;
        }
        disc_texels.emplace_back(then.x, then.y, now.x, now.y);
        if (shadows) {
            const auto shadow = discs.shadows.begin() + k * Shadow::DISC_TEXELS;
            disc_texels.insert(disc_texels.end(), shadow, shadow + Shadow::DISC_TEXELS);
        }
    }
    write_float_texture(disc_data,
            {Disc::DATA_TEXELS + 1 + (shadows ? Shadow::DISC_TEXELS : 0), discs.size()},
            &disc_texels[0].x);
}

void HdrRenderer::set_rings(std::span<const float> covered) {
    using Constants::Graphics::RING_BINS;
    write_float_texture(ring_data,
            {RING_BINS, static_cast<unsigned int>(covered.size() / (4 * RING_BINS))},
            covered.data());
}

// The stars that light the lit discs, on frames that have them: every setUniform() syncs with
// NVIDIA's threaded driver
void HdrRenderer::set_lights(sf::Shader& shader, const Frame& frame) {
    if (frame.light_count > 0) {
        shader.setUniform("light_count", frame.light_count);
        shader.setUniformArray("lights", frame.lights.data(), frame.lights.size());
    }
}

// The nearest disc of each pixel: its depth's log2, its coverage and its index, by a depth test,
// raw GL that SFML's state cache doesn't track. The target is made with the first discs, in the
// deposits' size.
void HdrRenderer::draw_disc_depths(const Disc::Batch& discs) {
    if (nearest_discs.getSize() != deposits.getSize()) {
        resize_float_target(nearest_discs, deposits.getSize(), 24);
        // SFML sets a target's GL states anew at its first draw, which would turn off the depth
        // test: set them now
        nearest_discs.resetGLStates();
    }
    nearest_discs.clear(sf::Color::Transparent);  // and its framebuffer bound
    glClearDepth(1.0);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    nearest_discs.draw(discs.quads, replacing(disc_depth_shader));
    glDisable(GL_DEPTH_TEST);
    nearest_discs.display();
}

// The world trails' segments, as the trails show them, newest first: each in front of older light
// where it half covers a pixel (see the segment shader), by a depth test, raw GL that SFML's state
// cache doesn't track
void HdrRenderer::draw_world_trails(const sf::VertexArray& world_segments, const Frame& frame,
        float ev_scale, bool discs) {
    using ColorMode = Config::Graphics::ColorMode;
    using namespace Constants::Graphics;
    const bool velocities =
            frame.color_mode == ColorMode::SPEED || frame.color_mode == ColorMode::DOPPLER;
    sf::Shader& shader = discs ? velocities ? occluded_velocity_world_shader : occluded_world_shader
                         : velocities ? velocity_world_shader
                                      : world_shader;
    const bool tent = frame.body_diameter_px <= 1;
    shader.setUniform("color_mode", static_cast<int>(frame.color_mode));
    if (velocities) {
        shader.setUniform("velocity_scale",
                std::max(frame.velocity_scale, static_cast<float>(VELOCITY_SCALE_MIN)));
    }
    shader.setUniform("kernel", tent ? 1 : 2);
    shader.setUniform("body_diameter", static_cast<float>(frame.body_diameter_px));
    shader.setUniform("depth_cue", frame.depth_cue);
    shader.setUniform("target_size", sf::Glsl::Vec2(sf::Vector2f(deposits.getSize())));
    shader.setUniform("exposure", exposure[exposure_index].getTexture());
    shader.setUniform("locked_white", frame.locked_white.value_or(0.f));
    shader.setUniform("ev_scale", ev_scale);
    shader.setUniform("tone", ToneMath::softening(frame.stretch, frame.exposure_gain));
    shader.setUniform("fade_time", static_cast<float>(frame.trails_fade_s));
    world_trails.clear(sf::Color::Transparent);  // and its framebuffer bound
    glClearDepth(1.0);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    sf::RenderStates states(brightest);
    states.shader = &shader;
    world_trails.draw(world_segments, states);
    glDisable(GL_DEPTH_TEST);
    world_trails.display();
}

// While trails run, the segments from where the bodies were last frame: none on the first frame
// of trails, or after they were reset (the view jumped), or while paused
void HdrRenderer::update_segments(const sf::VertexArray& bodies, const Frame& frame) {
    segments.clear();
    if (frame.trails_fade_s <= 0.0 || trails_cleared) {
        previous_valid = false;
    }
    if (frame.trails_fade_s <= 0.0 || frame.paused) {
        return;
    }
    if (previous_valid && previous.size() == bodies.getVertexCount()) {
        append_trail_segments(bodies, group_drawn, previous, segments);
    }
    else {
        previous.resize(bodies.getVertexCount());
        for (size_t i = 0; i < previous.size(); i++) {
            previous[i] = bodies[i].position;
        }
    }
    previous_valid = true;
}

// The previous trails, aged, taken where this frame's light or trail segments take over, see the
// trail shader. They start anew when turned on.
void HdrRenderer::draw_trails(const Frame& frame, float ev_scale) {
    sf::RenderTexture& previous = trails[trail_index];
    if (!trails_shown || trails_cleared) {
        previous.clear(sf::Color::Transparent);
        previous.display();
    }
    trails_shown = true;
    trails_cleared = false;
    trail_index = 1 - trail_index;
    sf::RenderTexture& next = trails[trail_index];
    trail_shader.setUniform("exposure", exposure[exposure_index].getTexture());
    trail_shader.setUniform("locked_white", frame.locked_white.value_or(0.f));
    trail_shader.setUniform("ev_scale", ev_scale);
    trail_shader.setUniform("frame_time",
            frame.paused ? 0.f : static_cast<float>(frame.frame_time_s));
    trail_shader.setUniform("fade_time", static_cast<float>(frame.trails_fade_s));
    next.draw(sf::Sprite(previous.getTexture()), replacing(trail_shader));
    next.display();
    image = &next;
}

// The auto white point of this frame's light, all on the GPU: the blocks' brightest light (the
// reduce shader), their histogram, then the white point, followed from the previous one, which is
// kept in absolute terms (rescaled by the gain's change: zooming alone doesn't move it). The
// histogram's bins are centred on the previous white point, so they hold it wherever the light
// goes, and what is beyond them counts at their ends: light that changed by more than half their
// range moves the white point there, and the next frame's bins with it. It is AUTO_WHITE_MIN in
// absolute terms at least, so that a faint body alone isn't stretched to white, but with discs, or
// in a scene lit by stars (Frame::reflected), nothing floors it: a disc near the eye spreads its
// light thinly over the window, reflected light is ~1e-9 of a star's, and the exposure follows them
// down. The stars of a lit scene aren't metered (the unmetered circles): they overexpose, as the
// sun does in a photograph of what it lights, and so may the brightest of what they light, the
// blocks above LIT_WHITE_QUANTILE: a planet reflects a million times a small body's light, and
// metered to AUTO_WHITE_QUANTILE, a handful of planets in view left the belts and rings around them
// black. A body at its real size is a surface, though, which loses its shading overexposed: with
// discs the frame meters (Frame::disc_white_share above 0) the light on them has a histogram of its
// own, and the white point goes that share of the way up to theirs. The points of a belt behind a
// planet light a thousand times its blocks, and their brightest fiftieth held none of it. Where the
// white point jumps to the measured one, it is measured EXPOSURE_SNAP_PASSES times, each centred on
// the last, so that it is there in one frame from anywhere. Uniforms are set only when they change:
// every setUniform() syncs with NVIDIA's threaded driver.
void HdrRenderer::measure_exposure(const Frame& frame, bool discs) {
    using namespace Constants::Graphics;
    const float white_floor = static_cast<float>(
            discs || frame.reflected
                    ? AUTO_WHITE_SMALLEST
                    : std::max(AUTO_WHITE_MIN / frame.exposure_gain,
                              static_cast<double>(AUTO_WHITE_SMALLEST)));
    if (white_floor != min_white) {
        min_white = white_floor;
        for (size_t k = 0; k < white_shaders.size(); k++) {
            white_shaders[k].setUniform("min_white", min_white);
            for (sf::Shader* shader : {&histogram_shaders[k], &white_shaders[k]}) {
                shader->setUniform("start_log2", ToneMath::histogram_log2_min(min_white));
            }
        }
    }
    const float quantile = frame.reflected ? LIT_WHITE_QUANTILE : AUTO_WHITE_QUANTILE;
    if (quantile != white_quantile) {
        white_quantile = quantile;
        for (sf::Shader& shader : white_shaders) {
            shader.setUniform("quantile", white_quantile);
        }
    }
    const auto set_rescale = [this](double rescale) {
        for (size_t k = 0; k < white_shaders.size(); k++) {
            white_shaders[k].setUniform("rescale", static_cast<float>(rescale));
            for (sf::Shader* shader : {&histogram_shaders[k], &white_shaders[k]}) {
                shader->setUniform("shift", static_cast<float>(std::log2(rescale)));
            }
        }
    };
    const bool rescaled = frame.exposure_gain != exposure_gain;
    if (rescaled) {
        set_rescale(exposure_gain / frame.exposure_gain);
        exposure_gain = frame.exposure_gain;
    }
    // The discs' own white point only where it counts: its histogram and the white point's pass
    // are the plain ones otherwise
    const bool with_discs = discs && frame.disc_white_share > 0.f;
    if (with_discs && frame.disc_white_share != disc_share) {
        disc_share = frame.disc_white_share;
        white_shaders[1].setUniform("disc_share", disc_share);
    }
    sf::Shader& reduce = reduce_shaders[(frame.unmetered_count > 0 ? 1 : 0) + (discs ? 2 : 0)];
    reduce.setUniform("image", deposits.getTexture());
    reduce.setUniform("image_size", sf::Glsl::Ivec2(sf::Vector2i(deposits.getSize())));
    if (frame.unmetered_count > 0) {  // in the image's pixels, y up
        std::array<sf::Glsl::Vec3, Lighting::UNMETERED_MAX> circles{};
        for (int k = 0; k < frame.unmetered_count; k++) {
            const sf::Glsl::Vec3& c = frame.unmetered[k];
            circles[k] = {c.x, static_cast<float>(deposits.getSize().y) - c.y, c.z};
        }
        reduce.setUniform("unmetered_count", frame.unmetered_count);
        reduce.setUniformArray("unmetered", circles.data(), circles.size());
    }
    blocks.draw(sf::RectangleShape(sf::Vector2f(blocks.getSize())), replacing(reduce));
    blocks.display();

    sf::Shader& white_shader = white_shaders[with_discs ? 1 : 0];
    const size_t histograms = with_discs ? 2 : 1;
    for (size_t k = 0; k < histograms; k++) {
        histogram_shaders[k].setUniform("blocks_size",
                sf::Glsl::Ivec2(sf::Vector2i(blocks.getSize())));
    }
    const double adapt_s = std::chrono::duration<double>(EXPOSURE_ADAPT_TIME).count();
    white_shader.setUniform("adapt",
            static_cast<float>(1.0 - std::exp(-frame.frame_time_s / adapt_s)));
    white_shader.setUniform("snap", snap_exposure);
    const int passes = snap_exposure ? EXPOSURE_SNAP_PASSES : 1;
    for (int pass = 0; pass < passes; pass++) {
        white_shader.setUniform("previous", exposure[exposure_index].getTexture());
        histogram.clear(sf::Color::Transparent);
        for (size_t k = 0; k < histograms; k++) {
            histogram_shaders[k].setUniform("previous", exposure[exposure_index].getTexture());
            sf::RenderStates histogram_states(additive);
            histogram_states.shader = &histogram_shaders[k];
            histogram.draw(block_points, histogram_states);
        }
        histogram.display();
        exposure_index = 1 - exposure_index;
        exposure[exposure_index].draw(sf::RectangleShape({1.f, 1.f}), replacing(white_shader));
        exposure[exposure_index].display();
        if (rescaled && pass == 0) {  // the white point is in this frame's light from here on
            set_rescale(1.0);
        }
    }
    snap_exposure = false;
}

// The bloom pyramid: this frame's light above the threshold, downsampled level by level, then
// each level blurred into the next larger one, so that the first holds them all
void HdrRenderer::draw_bloom(float locked_white, float ev_scale) {
    const auto pass = [](sf::RenderTexture& target, const sf::Shader& shader,
                              const sf::BlendMode& blend) {
        sf::RenderStates states(blend);
        states.shader = &shader;
        target.draw(sf::RectangleShape(sf::Vector2f(target.getSize())), states);
        target.display();
    };
    const auto set_sizes = [](sf::Shader& shader, const sf::RenderTexture& source,
                                   const sf::RenderTexture& target) {
        const sf::Vector2f source_size(source.getSize());
        shader.setUniform("source", source.getTexture());
        shader.setUniform("texel", sf::Glsl::Vec2(1.f / source_size.x, 1.f / source_size.y));
        shader.setUniform("target_size", sf::Glsl::Vec2(sf::Vector2f(target.getSize())));
    };
    const sf::Vector2f image_size(deposits.getSize());
    bloom_prefilter_shader.setUniform("image", deposits.getTexture());
    bloom_prefilter_shader.setUniform("image_texel",
            sf::Glsl::Vec2(1.f / image_size.x, 1.f / image_size.y));
    bloom_prefilter_shader.setUniform("exposure", exposure[exposure_index].getTexture());
    bloom_prefilter_shader.setUniform("locked_white", locked_white);
    bloom_prefilter_shader.setUniform("ev_scale", ev_scale);
    pass(bloom_levels[0], bloom_prefilter_shader, sf::BlendNone);
    for (size_t k = 1; k < bloom_levels.size(); k++) {
        set_sizes(bloom_down_shader, bloom_levels[k - 1], bloom_levels[k]);
        pass(bloom_levels[k], bloom_down_shader, sf::BlendNone);
    }
    for (size_t k = bloom_levels.size() - 1; k > 0; k--) {
        set_sizes(bloom_up_shader, bloom_levels[k], bloom_levels[k - 1]);
        pass(bloom_levels[k - 1], bloom_up_shader, additive);
    }
}

std::array<sf::Shader*, 17> HdrRenderer::light_shaders() {
    return {&deposit_shader, &velocity_deposit_shader, &occluded_deposit_shader,
            &occluded_velocity_deposit_shader, &segment_shader, &velocity_segment_shader,
            &occluded_segment_shader, &occluded_velocity_segment_shader, &world_shader,
            &velocity_world_shader, &occluded_world_shader, &occluded_velocity_world_shader,
            &disc_shader, &velocity_disc_shader, &sweep_shader, &velocity_sweep_shader,
            &disc_depth_shader};
}

float HdrRenderer::read_white_point() {
    return read_pixels(exposure[exposure_index], {{0, 0}, {1, 1}}).at(0);
}

std::vector<float> HdrRenderer::read_image(sf::IntRect rect) {
    return read_pixels(*image, rect);
}

std::vector<float> HdrRenderer::read_bloom(sf::IntRect rect) {
    return read_pixels(bloom_levels[0], rect);
}

std::vector<float> HdrRenderer::read_world_trails(sf::IntRect rect) {
    return read_pixels(world_trails, rect);
}

std::vector<float> HdrRenderer::read_nearest_discs(sf::IntRect rect) {
    return read_pixels(nearest_discs, rect);
}
