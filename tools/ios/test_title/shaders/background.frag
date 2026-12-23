layout(location = 0) in vec2 i_uv;
layout(location = 0) out vec4 o_color;
void main() {
    vec3 c = mix(vec3(0.02, 0.05, 0.16), vec3(0.30, 0.10, 0.34), i_uv.y);
    vec2 cell = abs(fract(vec2(i_uv.x * 16.0 * aspect() / 1.7777778, i_uv.y * 9.0)) - 0.5);
    c += vec3(0.05) * step(0.48, max(cell.x, cell.y));
    c += vec3(0.10, 0.22, 0.30) * exp(-60.0 * abs(i_uv.y - 0.22 - 0.05 * sin(i_uv.x * 9.0 + seconds())));
    o_color = vec4(c, 1.0);
}
