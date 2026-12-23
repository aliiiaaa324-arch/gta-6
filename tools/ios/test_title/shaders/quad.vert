layout(location = 0) out vec2 o_uv;
void main() {
    int v = gl_VertexIndex;
    vec2 p = vec2(v == 1 || v == 2 || v == 4 ? 1.0 : 0.0, v == 2 || v == 4 || v == 5 ? 1.0 : 0.0);
    o_uv = vec2(p.x, 1.0 - p.y);
    gl_Position = vec4(mix(rect().xy, rect().zw, p), 0.5, 1.0);
}
