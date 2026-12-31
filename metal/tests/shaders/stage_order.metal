#include <metal_stdlib>
using namespace metal;

template<typename T>
struct spvDescriptor
{
    T value;
};

struct PushBlock
{
    uint user[32];
    uint heap_lo;
    uint heap_hi;
    uint code_lo;
    uint code_hi;
};

struct spvDescriptorSetBuffer1
{
    spvDescriptor<texture2d<float>> images [[id(0)]][1];
};

static inline device uint* at(constant PushBlock& p, uint offset)
{
    return (device uint*)(((ulong(p.heap_hi) << 32) | ulong(p.heap_lo)) + ulong(offset));
}

static inline uint work(uint h, uint loops)
{
    for (uint k = 0; k < loops; ++k)
        h = h * 1664525u + 1013904223u;
    return h;
}

// user: 0 where the compute step wrote its number, 1 loops a vertex, 2 loops a pixel, 3 image slot of the pass before or ~0, 4 triangles.
struct Shape
{
    float4 gl_Position [[position]];
    uint number [[flat]] [[user(locn0)]];
    uint idle [[flat]] [[user(locn1)]];
};

vertex Shape vs_shape(uint i [[vertex_id]], constant PushBlock& push [[buffer(0)]])
{
    Shape out = {};
    // The first two triangles cover the target, the others are too small for a pixel.
    const float2 corner[6] = { float2(-1, -1), float2(1, -1), float2(-1, 1), float2(1, -1), float2(1, 1), float2(-1, 1) };
    out.gl_Position = i < 6u ? float4(corner[i], 0.0, 1.0) : float4(float(i % 97u) / 97.0 - 0.5, 0.25, 0.0, 1.0);
    out.idle = work(i, push.user[1]);
    out.number = at(push, push.user[0])[i % 4096u];
    return out;
}

fragment float4 ps_shape(Shape in [[stage_in]], const device spvDescriptorSetBuffer1& spvDescriptorSet1 [[buffer(1)]], constant PushBlock& push [[buffer(2)]])
{
    uint before = 0u;
    if (push.user[3] != ~0u) {
        const device spvDescriptor<texture2d<float>>* images = spvDescriptorSet1.images;
        before = uint(images[push.user[3]].value.read(uint2(in.gl_Position.xy)).x * 255.0 + 0.5);
    }
    const uint idle = work(uint(in.gl_Position.x), push.user[2]);
    const uint sum = (before + in.number) % 251u;
    return float4(float(sum) / 255.0, (idle ^ in.idle) == 0x9e3779b9u ? 0.5 : 0.0, 0.0, 1.0);
}

// user: 0 from, 1 to, 2 loops, 3 what is added.
kernel void cs_number(constant PushBlock& push [[buffer(0)]], uint i [[thread_position_in_grid]])
{
    const uint idle = work(i, push.user[2]);
    at(push, push.user[1])[i % 4096u] = (at(push, push.user[0])[(i + 1u) % 4096u] + push.user[3] + (idle == 0x9e3779b9u && i == 0xffffffffu ? 1u : 0u)) % 251u;
}
