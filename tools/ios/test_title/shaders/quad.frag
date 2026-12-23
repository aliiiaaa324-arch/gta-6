layout(location = 0) in vec2 i_uv;
layout(location = 0) out vec4 o_color;
void main() {
    uint image = in_table(8u, texture_index());
    uint s = literal_sampler();
    o_color = texture(sampler2D(images[nonuniformEXT(image)], samplers[nonuniformEXT(s)]), i_uv);
}
