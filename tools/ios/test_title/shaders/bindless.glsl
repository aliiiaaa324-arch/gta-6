// The contract's tables: textures, samplers, and the hash table that takes a descriptor's words to its index in them.
layout(set = 0, binding = 0) uniform texture2D images[];
layout(set = 0, binding = 1) uniform sampler samplers[];
layout(set = 0, binding = 2, std430) readonly buffer DescMap { uint w[]; } desc_map;
layout(set = 0, binding = 8, rgba32f) uniform writeonly image2D out_images[];

uint desc_lookup(uint w0, uint w1, uint w2, uint w3, uint w4, uint w5, uint w6, uint w7) {
    uint idx = 0u;
    uint h = (((((((((((((((2166136261u ^ w0) * 16777619u) ^ w1) * 16777619u) ^ w2) * 16777619u) ^ w3) * 16777619u) ^ w4)
             * 16777619u) ^ w5) * 16777619u) ^ w6) * 16777619u) ^ w7) * 16777619u;
    uint mask = desc_map.w[0];
    for (uint k = 0u; k < 8u; ++k) {
        uint b = ((h + k) & mask) * 10u;
        if (desc_map.w[b + 1u] == w0 && desc_map.w[b + 2u] == w1 && desc_map.w[b + 3u] == w2 && desc_map.w[b + 4u] == w3 &&
            desc_map.w[b + 5u] == w4 && desc_map.w[b + 6u] == w5 && desc_map.w[b + 7u] == w6 && desc_map.w[b + 8u] == w7) {
            idx = desc_map.w[b + 9u];
            break;
        }
    }
    return idx;
}

// The index of descriptor `i` of the table that root argument `argument` points at.
uint in_table(uint argument, uint i) {
    uint64_t base = uint64_t(user_data.s[33]) << 32 | uint64_t(user_data.s[32]);
    Words t = Words(base + uint64_t(user_data.s[ROOT + argument] + i * 32u));
    return desc_lookup(t.w[0], t.w[1], t.w[2], t.w[3], t.w[4], t.w[5], t.w[6], t.w[7]);
}
// A bilinear, clamping sampler written into the shader, as the game's compiler does (index.json lists it as a literal one).
uint literal_sampler() { return desc_lookup(0x92u, 0x00FFF000u, 0x00500000u, 0u, ~0u, ~0u, ~0u, ~0u); }
