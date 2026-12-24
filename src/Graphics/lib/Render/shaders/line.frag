// A line drawn over the image (draw_lines()), in its vertices' colours: behind the nearest disc at
// a pixel, it is hidden by as much as the disc covers the pixel. Its depth there, from the code
// its ends carry, which varies linearly along it on screen: in perspective d_t over the depth
// along the view's axis, which the pixel's line of sight makes a distance from the eye, as the
// discs' depths are; in orthographic the depth behind the discs' front plane over d_t, in front of
// which nothing is hidden.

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
