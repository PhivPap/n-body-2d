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
// With DISCS (the nearest discs' coverage), a window counts at most as what each of its pixels
// that discs cover would hold of it: a disc is a surface, also at its limb, where little is around
// it, and one as small as a splat a point, so that what it counts doesn't jump where it turns into
// one. And where the block's brightest window is wholly on discs, its light goes on in g too, for
// the discs' own white point: the blocks whose brightest light is a disc's (reading the coverage
// of every window, to find the brightest one on discs, cost 0.15 ms a frame on NVIDIA at
// 1600x900).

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
    float covered = 0.0;  // of the window's pixels, by discs
    float on_discs = 0.0;
#ifdef DISCS
    ivec2 first = ivec2(brightest) - 1;
    vec4 cover = vec4(texelFetch(nearest, first, 0).g,
            texelFetch(nearest, first + ivec2(1, 0), 0).g,
            texelFetch(nearest, first + ivec2(0, 1), 0).g, texelFetch(nearest, first + 1, 0).g);
    covered = dot(cover, vec4(1.0));
    if (min(min(cover.x, cover.y), min(cover.z, cover.w)) > INSIDE) {
        on_discs = m;
    }
#endif
    m *= 1.0 + (4.0 / max(covered, 1.0) - 1.0) * alone * alone;
    gl_FragColor = vec4(m, on_discs, 0.0, 0.0);
}
