// The fence a title hands IDStorageQueueX::EnqueueSignal. On arm64 the title holds a guest-callable proxy of the D3D12 layer, not the host
// object the queue signals; this finds the host object behind it. It is a file of its own because it includes the COM proxy layer, whose
// argument codecs would change the frame adapters of dstorage.cpp's slots (they take object pointers as plain words).
#if !defined(__x86_64__)
#include <windows.h>
#include <d3d12.h>

#include <gta6rt/com_proxy.hpp>

#include <cstdint>

namespace rt::gdk {

// A proxy the generic COM layer made, or one a layer built by hand and told the registry how to resolve (the Xbox-ABI proxies of
// d3d12_vulkan); null for a pointer that is neither or whose object is not a fence.
ID3D12Fence* dstorage_host_fence(uint64_t guest) {
    if (!guest) return nullptr;
    gta6rt::com::Registry& registry = gta6rt::com::Registry::get();
    ::IUnknown* object = nullptr;
    if (const gta6rt::com::Proxy* proxy = registry.lookup(reinterpret_cast<const void*>(static_cast<uintptr_t>(guest))))
        object = proxy->unk;
    else
        object = registry.resolve_foreign(guest);
    return object ? dynamic_cast<ID3D12Fence*>(object) : nullptr;
}

}  // namespace rt::gdk
#endif
