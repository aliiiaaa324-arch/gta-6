// Argument translators for the D3D12 structures that embed interface pointers. A guest passes these structures with its
// own proxy pointers inside (ID3D12Resource* in a barrier, ID3D12RootSignature* in a pipeline description); the host
// implementation needs its own objects there. Each codec copies the structure (or array), replaces the interface
// pointers with the host objects behind them, hands the copy to the host function and drops it afterwards.
//
// Include after <d3d12.h> and <gta6rt/com_proxy.hpp>. Used by the generated slot tables (tools/gen_com_slots.py), which
// route a method through these codecs simply because the parameter type matches.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <type_traits>
#include <vector>

#include <gta6rt/com_proxy.hpp>

namespace gta6rt::com::d3d12 {

template <class T>
inline T* unwrap_ptr(const T* guest_side) {
    return com::unwrap<std::remove_cv_t<T>>(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(guest_side)));
}

// `ResourceBarrier(UINT NumBarriers, const D3D12_RESOURCE_BARRIER* pBarriers)`
inline void translate_barrier(D3D12_RESOURCE_BARRIER& b) {
    switch (b.Type) {
    case D3D12_RESOURCE_BARRIER_TYPE_TRANSITION:
        b.Transition.pResource = unwrap_ptr(b.Transition.pResource);
        break;
    case D3D12_RESOURCE_BARRIER_TYPE_ALIASING:
        b.Aliasing.pResourceBefore = unwrap_ptr(b.Aliasing.pResourceBefore);
        b.Aliasing.pResourceAfter = unwrap_ptr(b.Aliasing.pResourceAfter);
        break;
    case D3D12_RESOURCE_BARRIER_TYPE_UAV:
        b.UAV.pResource = unwrap_ptr(b.UAV.pResource);
        break;
    default:
        break;
    }
}

// One entry of a pipeline state stream (`CD3DX12_PIPELINE_STATE_STREAM_SUBOBJECT`): a 4-byte type, the payload at its
// natural alignment, the whole thing padded to pointer size.
struct SubobjectShape {
    uint32_t align;
    uint32_t size;
};

template <class T>
constexpr SubobjectShape shape() {
    return {static_cast<uint32_t>(alignof(T)), static_cast<uint32_t>(sizeof(T))};
}

// A payload size for each pipeline-state subobject type; {0,0} for a type this build does not know (the walk then stops
// and the rest of the stream reaches the host untranslated, which is logged).
inline SubobjectShape subobject_shape(uint32_t type) {
    switch (type) {
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE: return shape<ID3D12RootSignature*>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS:
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS:
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DS:
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_HS:
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS:
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS:
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS:
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS: return shape<D3D12_SHADER_BYTECODE>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_STREAM_OUTPUT: return shape<D3D12_STREAM_OUTPUT_DESC>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND: return shape<D3D12_BLEND_DESC>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK: return shape<UINT>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER: return shape<D3D12_RASTERIZER_DESC>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL: return shape<D3D12_DEPTH_STENCIL_DESC>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_INPUT_LAYOUT: return shape<D3D12_INPUT_LAYOUT_DESC>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_IB_STRIP_CUT_VALUE: return shape<D3D12_INDEX_BUFFER_STRIP_CUT_VALUE>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY: return shape<D3D12_PRIMITIVE_TOPOLOGY_TYPE>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS: return shape<D3D12_RT_FORMAT_ARRAY>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT: return shape<DXGI_FORMAT>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC: return shape<DXGI_SAMPLE_DESC>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_NODE_MASK: return shape<UINT>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CACHED_PSO: return shape<D3D12_CACHED_PIPELINE_STATE>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_FLAGS: return shape<D3D12_PIPELINE_STATE_FLAGS>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1: return shape<D3D12_DEPTH_STENCIL_DESC1>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VIEW_INSTANCING: return shape<D3D12_VIEW_INSTANCING_DESC>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL2: return shape<D3D12_DEPTH_STENCIL_DESC2>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER1: return shape<D3D12_RASTERIZER_DESC1>();
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER2: return shape<D3D12_RASTERIZER_DESC2>();
    default: return {0, 0};
    }
}

inline uint32_t round_up(uint32_t v, uint32_t a) { return (v + a - 1) / a * a; }

// Replaces the root signature proxy inside a copied stream. Returns the number of subobjects walked; a stream that ends
// in a type this build does not know is left untranslated from that point (and reported).
inline size_t translate_stream(uint8_t* base, size_t size) {
    size_t off = 0, count = 0;
    while (off + 4 <= size) {
        uint32_t type;
        std::memcpy(&type, base + off, 4);
        const SubobjectShape s = subobject_shape(type);
        if (s.size == 0) {
            std::fprintf(stderr, "[rt] com: pipeline state stream has an unknown subobject type %u at +%zu\n", type, off);
            break;
        }
        const size_t payload = off + round_up(4, s.align);
        if (payload + s.size > size) break;
        if (type == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE) {
            ID3D12RootSignature* guest;
            std::memcpy(&guest, base + payload, sizeof guest);
            ID3D12RootSignature* host = unwrap_ptr(guest);
            std::memcpy(base + payload, &host, sizeof host);
        }
        off += round_up(round_up(4, s.align) + s.size, 8);
        ++count;
    }
    return count;
}

}  // namespace gta6rt::com::d3d12

namespace gta6rt::frame {

// ResourceBarrier: the array's length is the previous parameter.
template <class Prev>
struct ArgCodec<const D3D12_RESOURCE_BARRIER*, Prev, std::enable_if_t<std::is_integral_v<Prev>>> {
    static constexpr bool kCustom = true;
    struct Holder {
        std::vector<D3D12_RESOURCE_BARRIER> items;
        bool present = false;
        Holder(const gta6rt_guest_frame* f, unsigned index) {
            const uintptr_t arr = static_cast<uintptr_t>(int_slot(f, index));
            present = arr != 0;
            const uint32_t count = index > 0 ? static_cast<uint32_t>(int_slot(f, index - 1)) : 0u;
            if (!present) return;
            items.resize(count);
            if (count) std::memcpy(items.data(), reinterpret_cast<const void*>(arr), count * sizeof(D3D12_RESOURCE_BARRIER));
            for (D3D12_RESOURCE_BARRIER& b : items) com::d3d12::translate_barrier(b);
        }
        const D3D12_RESOURCE_BARRIER* get() { return present ? items.data() : nullptr; }
        void finish() {}
    };
};

// CopyTextureRegion's source and destination.
template <class Prev>
struct ArgCodec<const D3D12_TEXTURE_COPY_LOCATION*, Prev> {
    static constexpr bool kCustom = true;
    struct Holder {
        D3D12_TEXTURE_COPY_LOCATION loc{};
        bool present = false;
        Holder(const gta6rt_guest_frame* f, unsigned index) {
            const uintptr_t p = static_cast<uintptr_t>(int_slot(f, index));
            present = p != 0;
            if (!present) return;
            std::memcpy(&loc, reinterpret_cast<const void*>(p), sizeof loc);
            loc.pResource = com::d3d12::unwrap_ptr(loc.pResource);
        }
        const D3D12_TEXTURE_COPY_LOCATION* get() { return present ? &loc : nullptr; }
        void finish() {}
    };
};

// CreateGraphicsPipelineState / LoadGraphicsPipeline
template <class Prev>
struct ArgCodec<const D3D12_GRAPHICS_PIPELINE_STATE_DESC*, Prev> {
    static constexpr bool kCustom = true;
    struct Holder {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
        bool present = false;
        Holder(const gta6rt_guest_frame* f, unsigned index) {
            const uintptr_t p = static_cast<uintptr_t>(int_slot(f, index));
            present = p != 0;
            if (!present) return;
            std::memcpy(&desc, reinterpret_cast<const void*>(p), sizeof desc);
            desc.pRootSignature = com::d3d12::unwrap_ptr(desc.pRootSignature);
        }
        const D3D12_GRAPHICS_PIPELINE_STATE_DESC* get() { return present ? &desc : nullptr; }
        void finish() {}
    };
};

// CreateComputePipelineState / LoadComputePipeline
template <class Prev>
struct ArgCodec<const D3D12_COMPUTE_PIPELINE_STATE_DESC*, Prev> {
    static constexpr bool kCustom = true;
    struct Holder {
        D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
        bool present = false;
        Holder(const gta6rt_guest_frame* f, unsigned index) {
            const uintptr_t p = static_cast<uintptr_t>(int_slot(f, index));
            present = p != 0;
            if (!present) return;
            std::memcpy(&desc, reinterpret_cast<const void*>(p), sizeof desc);
            desc.pRootSignature = com::d3d12::unwrap_ptr(desc.pRootSignature);
        }
        const D3D12_COMPUTE_PIPELINE_STATE_DESC* get() { return present ? &desc : nullptr; }
        void finish() {}
    };
};

// ID3D12Device2::CreatePipelineState / ID3D12PipelineLibrary1::LoadPipeline: a stream of subobjects.
template <class Prev>
struct ArgCodec<const D3D12_PIPELINE_STATE_STREAM_DESC*, Prev> {
    static constexpr bool kCustom = true;
    struct Holder {
        D3D12_PIPELINE_STATE_STREAM_DESC desc{};
        std::vector<uint8_t> bytes;
        bool present = false;
        Holder(const gta6rt_guest_frame* f, unsigned index) {
            const uintptr_t p = static_cast<uintptr_t>(int_slot(f, index));
            present = p != 0;
            if (!present) return;
            std::memcpy(&desc, reinterpret_cast<const void*>(p), sizeof desc);
            if (!desc.pPipelineStateSubobjectStream || !desc.SizeInBytes) return;
            bytes.resize(desc.SizeInBytes);
            std::memcpy(bytes.data(), desc.pPipelineStateSubobjectStream, bytes.size());
            com::d3d12::translate_stream(bytes.data(), bytes.size());
            desc.pPipelineStateSubobjectStream = bytes.data();
        }
        const D3D12_PIPELINE_STATE_STREAM_DESC* get() { return present ? &desc : nullptr; }
        void finish() {}
    };
};

}  // namespace gta6rt::frame
