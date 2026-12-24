// The image onto the window: an asinh stretch to the white point, the pixel's hue at full
// brightness turning white near it, or in Density mode the luminance through the colormap, and the
// selected bodies in the selection colour at full brightness. Only this frame's light turns white:
// trails keep their bodies' colour, however bright. With trails and bodies with a radius (WORLD),
// whose light the phosphor leaves out, that light adds to its trails (a ring's particles before
// their planet), and the world trails go with them, the brighter of each. With discs (DISCS), a
// pixel keeps its hue by as much as the nearest disc covers it: a disc is a surface, which turns
// white no more than a lit planet does when it sets the white point. It covers the grid as much as
// it is bright: entirely from the grid's own brightness up.

uniform sampler2D image;
uniform bool trails;                        // the image is the trails, see the trail pass
uniform float fade_time;                    // trails: seconds
#ifdef WORLD
uniform sampler2D sized;                    // the light of the bodies with a radius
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
    vec3 now = c;  // this frame's light, without its trails
    if (trails) {  // the light shown at that share, keeping its hue
        now = texture2D(highlights, uv).rgb;
        selected = pixel.a < 0.0;
        shown = max(0.0, 1.0 - (selected ? -1.0 - pixel.a : pixel.a) / fade_time);
        float I = dot(c, LUMA);
        c *= I > 0.0 ? beta * tone_sinh(min(tone_asinh(I / beta) / A, 1.0) * shown * A) / I : 0.0;
#ifdef WORLD
        vec4 kept = texture2D(world_trails, uv);
        c = max(c + texture2D(sized, uv).rgb, kept.rgb);
        shown = selected ? max(shown, kept.a) : kept.a;
        selected = selected || kept.a > 0.0;
#endif
    }
    if (bloom) {
        vec3 glow = bloom_strength * texture2D(bloom_image, uv).rgb;
        c += glow;
        now += glow;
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
            float lit = trails ? tone_asinh(dot(now, LUMA) / beta) / A : d;
            float whiten = clamp((lit - (1.0 - desaturation)) / desaturation, 0.0, 1.0);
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
