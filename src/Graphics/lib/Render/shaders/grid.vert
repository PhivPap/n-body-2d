// The square of the plane z = 0 that may show, in its radii from its centre, through the camera:
// camera coordinates, then clip coordinates whose w is the depth in perspective, so that the GPU
// clips the square at the near plane and interpolates the positions in the plane
// perspective-correctly

uniform bool perspective;
uniform vec3 eye;          // from the square's centre, in its radii
uniform vec3 right;
uniform vec3 down;
uniform vec3 forward;
uniform float scale;       // perspective: the focal length (px); orthographic: px per radius
uniform vec2 axis_px;      // where the view axis meets the window
uniform vec2 target_size;  // pixels
uniform float near_depth;  // perspective: in radii
out vec2 plane;            // from the square's centre, in its radii

void main() {
    plane = gl_Vertex.xy;
    vec3 offset = vec3(plane, 0.0) - eye;
    vec3 camera = vec3(dot(offset, right), dot(offset, down), dot(offset, forward));
    float w = perspective ? camera.z : 1.0;
    vec2 window = axis_px * w + scale * camera.xy;  // the window position, times w
    gl_Position = vec4(2.0 * window.x / target_size.x - w, w - 2.0 * window.y / target_size.y,
            perspective ? camera.z - 2.0 * near_depth : 0.0, w);
}
