// Bloom, into the first, half-size level: the image's 4x4 box average around each of its pixels,
// 4 bilinear taps at the centres of its quarters (the image is filtered smoothly for this pass),
// weighted by a soft threshold relative to the shown white point. The weight is that of the
// brightest of the nine boxes around, its own and its neighbours': a body's splat (2x2 pixels at
// the body size of 1 px) is whole in one of the boxes near those that hold some of it, wherever it
// is on the pixels, so every box takes the share of its light that the whole body's calls for, and
// its glow is the same wherever it is. Each box by its own light, a body far above the cap filled
// four boxes or nine by where it sat, and glowed 9/4 as much in the one place as in the other: it
// pulsed as it moved.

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
