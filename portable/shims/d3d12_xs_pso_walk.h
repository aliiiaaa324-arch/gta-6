// Walking an Xbox pipeline state stream (the subobjects of a D3D12_PIPELINE_STATE_STREAM_DESC, laid out as the console does), and
// the one change the arm64 build makes to a stream it hands the host: the root signature pointers.
//
// Header only, with nothing but d3d12.h behind it, so a test builds it alone (shims_core/tests/pso_walk_test.cpp).
#pragma once

#include "d3d12_xs_pso_stream.h"

#include <d3d12.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace rt::d3d12_xs::pso_walk {

// Streams beyond this are refused: a title's PSO stream is a few kilobytes.
inline constexpr std::size_t kMaxStreamBytes = 64 * 1024;

struct Layout {
    std::size_t size;
    std::size_t align;
};

// Size and alignment of each subobject payload this module walks (the SDK's D3D12_PIPELINE_STATE_SUBOBJECT_TYPE).
// VIEW_INSTANCING and unknown types are not modelled: a stream with one is not captured.
inline bool layout_of(unsigned type, Layout& out) {
    switch (type) {
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE: out = {8, 8}; return true;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_HS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS:
            out = {sizeof(D3D12_SHADER_BYTECODE), 8};
            return true;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_STREAM_OUTPUT: out = {sizeof(D3D12_STREAM_OUTPUT_DESC), 8}; return true;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND: out = {sizeof(D3D12_BLEND_DESC), 4}; return true;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK: out = {4, 4}; return true;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER: out = {sizeof(D3D12_RASTERIZER_DESC), 4}; return true;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL: out = {sizeof(D3D12_DEPTH_STENCIL_DESC), 4}; return true;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_INPUT_LAYOUT: out = {sizeof(D3D12_INPUT_LAYOUT_DESC), 8}; return true;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_IB_STRIP_CUT_VALUE:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_NODE_MASK:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_FLAGS:
            out = {4, 4};
            return true;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS:
            out = {sizeof(D3D12_RT_FORMAT_ARRAY), 4};
            return true;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC: out = {sizeof(DXGI_SAMPLE_DESC), 4}; return true;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CACHED_PSO: out = {sizeof(D3D12_CACHED_PIPELINE_STATE), 8}; return true;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1: out = {sizeof(D3D12_DEPTH_STENCIL_DESC1), 4}; return true;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL2: out = {sizeof(D3D12_DEPTH_STENCIL_DESC2), 4}; return true;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER1: out = {sizeof(D3D12_RASTERIZER_DESC1), 4}; return true;
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER2: out = {sizeof(D3D12_RASTERIZER_DESC2), 4}; return true;
        default: return false;
    }
}

inline std::size_t align_up(std::size_t value, std::size_t align) { return (value + align - 1) / align * align; }

struct Subobject {
    unsigned type;
    std::size_t tag_offset;
    std::size_t payload;  // offset of the payload in the stream
    std::size_t size;
};

// Walks a stream laid out as the console does: u32 type, payload at its natural alignment, next entry 8-aligned
// (the measured console offsets: BLEND payload +0x8c, DEPTH_STENCIL1 entry at +0x210). False when a type is unknown
// or the entries do not end exactly at `size`.
inline bool walk(const unsigned char* stream, std::size_t size, std::vector<Subobject>& out, bool console = false) {
    out.clear();
    std::size_t off = 0;
    while (off < size) {
        if (size - off < 4) return false;
        unsigned type;
        std::memcpy(&type, stream + off, 4);
        type = pc_stream_type(type, console);
        Layout layout{};
        if (!layout_of(type, layout)) return false;
        const std::size_t payload = align_up(off + 4, layout.align);
        if (payload > size || layout.size > size - payload) return false;
        out.push_back({type, off, payload, layout.size});
        off = align_up(payload + layout.size, 8);
    }
    return off == size;
}

// Maps the root signature pointer the title wrote into a stream to the one the host's pipeline code can read. On arm64 the title's
// pointer is the COM layer's proxy for the object; a pointer the map does not know must come back unchanged.
using RootSignatureMap = ID3D12RootSignature* (*)(ID3D12RootSignature*);

enum class RootPatch {
    unchanged,  // nothing to change: no root signature, or `map` returned each pointer as it was (`out` stays empty)
    patched,    // `out` is a copy of the stream with the mapped pointers
    unwalked    // the stream is not one this module walks and no root signature heads it: `out` stays empty
};

// A copy of the stream in `desc` with the pointer of every ROOT_SIGNATURE subobject passed through `map` (a null pointer stays).
// The stream is walked as the host reads it: with the PC numbering first and, when that does not walk, the console's. A
// stream that walks neither way (a subobject type that is not modelled) is still patched when its first subobject is the root
// signature, which is where every stream the title builds puts it; otherwise it is reported as unwalked and left to the host.
// The title's own stream is never written.
inline RootPatch patch_root_signatures(const D3D12_PIPELINE_STATE_STREAM_DESC& desc, RootSignatureMap map,
                                       std::vector<unsigned char>& out) {
    out.clear();
    if (!map || !desc.pPipelineStateSubobjectStream || desc.SizeInBytes == 0 || desc.SizeInBytes > kMaxStreamBytes)
        return RootPatch::unchanged;
    const auto* source = static_cast<const unsigned char*>(desc.pPipelineStateSubobjectStream);
    const std::size_t size = desc.SizeInBytes;
    std::vector<Subobject> subs;
    const bool walked = walk(source, size, subs, false) || walk(source, size, subs, true);
    if (!walked) {
        subs.clear();
        unsigned first = ~0u;
        if (size >= 16) std::memcpy(&first, source, sizeof(first));
        if (size >= 16 && first == static_cast<unsigned>(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE))
            subs.push_back({first, 0, 8, 8});
    }
    for (const Subobject& sub : subs) {
        if (sub.type != static_cast<unsigned>(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE)) continue;
        ID3D12RootSignature* root = nullptr;
        std::memcpy(&root, source + sub.payload, sizeof(root));
        ID3D12RootSignature* host = root ? map(root) : nullptr;
        if (host == root) continue;
        if (out.empty()) out.assign(source, source + size);
        std::memcpy(out.data() + sub.payload, &host, sizeof(host));
    }
    if (!out.empty()) return RootPatch::patched;
    return walked ? RootPatch::unchanged : RootPatch::unwalked;
}

}  // namespace rt::d3d12_xs::pso_walk
