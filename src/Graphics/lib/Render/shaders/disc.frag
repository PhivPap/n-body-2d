// A body drawn at its real size, over the quad of its silhouette's bounds: its line of sight
// through the pixel's centre ray cast against its sphere, the pixel covered by as much as its
// centre is inside the silhouette (anti-aliased, by the angle from the sphere's centre in pixels),
// where it meets the sphere (its limb beside it) the pixel's depth: the squared ratio to d_t of
// its distance from the eye, or orthographic of its depth behind the front plane, as depth codes
// measure them (Cue.hpp). DISC_DEPTH keeps the nearest disc of every pixel: its depth's log2, its
// coverage and its index, by a depth test. Then each disc's light, spread over its area
// (Disc::light_per_px()), covers its pixels, as much as the nearest disc leaves of them if it is
// behind it; and a selected disc's alpha marks its rim, SELECT_RIM_PX wide, which the tonemap shows
// in the selection colour.
// Shadows on a lit disc (Shadow.hpp, which this mirrors), from its texels after its data: each
// star's light times the share of the star's disc that the casters between them leave in view
// from the pixel's place on the sphere (star_visible()), and times what the disc's ring lets by
// on its way to the star (ring_passes(): its shadow), then all of it times what the ring lets by
// towards the eye (the disc seen through its ring).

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
uniform int light_count;          // the stars that light lit discs (Lighting.hpp)
uniform vec4 lights[LIGHTS_MAX];  // their camera coordinates and radii over d_t
uniform sampler2D disc_data;  // see deposit.vert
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
