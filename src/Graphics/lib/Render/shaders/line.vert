// An end of a line drawn over the image, see line.frag

out vec4 line_color;
out float line_depth;
out vec2 window_px;   // the pixel's centre, y down

void main() {
    gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;
    line_color = gl_Color;
    line_depth = gl_MultiTexCoord0.x;
    window_px = gl_Vertex.xy;
}
