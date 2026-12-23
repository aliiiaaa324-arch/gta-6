layout(location = 0) out vec4 o_color;
void main() {
    float turn = seconds() * 0.9 + 2.0943951 * float(gl_VertexIndex);
    o_color = vec4(gl_VertexIndex == 0 ? 1.0 : 0.1, gl_VertexIndex == 1 ? 1.0 : 0.1, gl_VertexIndex == 2 ? 1.0 : 0.1, 0.9);
    gl_Position = vec4(0.62 * sin(turn) / aspect(), 0.62 * cos(turn) - 0.12, 0.5, 1.0);
}
