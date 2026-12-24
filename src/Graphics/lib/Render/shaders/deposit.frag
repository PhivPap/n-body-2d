// A body's light on the pixels of its splat. With DISCS, a body behind the nearest disc at a pixel
// (see disc.frag) is hidden by as much as the disc covers the pixel.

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
