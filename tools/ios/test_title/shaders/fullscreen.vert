layout(location = 0) out vec2 o_uv;
void main() {
    vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    o_uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.5, 1.0);
}
