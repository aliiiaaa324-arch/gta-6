#!/bin/bash
# Syntax-checks the two D3D12 Xbox-ABI shims (d3d12_xs.cpp, d3d12_xs_device.cpp) and the wall test for the iPhone: iPhoneOS SDK, arm64, FEXCore
# backend, where a vtable entry is a thunk the translated title can call (include/gta6rt/frame_adapter.hpp). The Mac is not a
# target of this port any more, so nothing here builds for it.
# usage: tools/ios/check_xs_shims.sh      (macOS with Xcode and python3; prints "OK|FAIL <config> <file>", exit 1 on any FAIL)
cd "$(dirname "$0")/../.." || exit 2
work=$(mktemp -d) || exit 2
trap 'rm -rf "$work"' EXIT
gen=$work/gen
mkdir -p "$gen/stubsrc"
dxh=third_party/DirectX-Headers/include

# The headers CMake generates for d3d12_vulkan (d3d12_vulkan/CMakeLists.txt): struct returns as an explicit first argument,
# and the stub bases of the interfaces the proxies derive from.
python3 -I -B d3d12_vulkan/tools/patch_d3d12_retval.py "$dxh/directx/d3d12.h" "$gen/d3d12.h" "$gen/stubsrc/d3d12.h" >/dev/null || {
    echo "FAIL generate patched d3d12.h"; exit 2; }
python3 -I -B d3d12_vulkan/tools/gen_d3d12_stubs.py --out "$gen/d3d12_stubs.h" --header "$gen/stubsrc/d3d12.h" \
    ID3D12GraphicsCommandList8 ID3D12CommandQueue ID3D12CommandAllocator ID3D12Fence1 ID3D12Device11 ID3D12DescriptorHeap \
    ID3D12Heap ID3D12Resource ID3D12QueryHeap ID3D12RootSignature ID3D12PipelineState ID3D12CommandSignature \
    ID3D12PipelineLibrary1 ID3D12ShaderCacheSession >/dev/null || { echo "FAIL generate d3d12_stubs.h"; exit 2; }

inc=(-I"$gen" -Id3d12_vulkan/include -Id3d12_vulkan/shims -Id3d12_vulkan/src -Id3d12_vulkan/platform -Ihud/include
     -Iportable/shims -Iportable/src -Iinclude -isystem compat/include -isystem "$dxh" -isystem "$dxh/directx"
     -isystem "$dxh/dxguids" -isystem third_party/Vulkan-Headers/include)
common=(-x c++ -std=c++20 -stdlib=libc++ -fsyntax-only -ferror-limit=5 -fno-omit-frame-pointer
        -Wno-deprecated-declarations -Wno-unused-parameter -Wno-missing-field-initializers
        -include d3d12_vulkan/platform/win32_host.h -DLEONIDA_VULKAN_DEVICE -DVK_USE_PLATFORM_METAL_EXT
        -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX)

ios_clang=$(xcrun --sdk iphoneos -f clang++ 2>/dev/null)
ios_sdk=$(xcrun --sdk iphoneos --show-sdk-path 2>/dev/null)
[ -n "$ios_clang" ] && [ -n "$ios_sdk" ] || {
    echo "FAIL no iPhoneOS SDK (run on macOS with Xcode)"; exit 2; }

status=0
check() {  # <config> <file> <compiler> <flags...>
    local config=$1 file=$2 cc=$3
    shift 3
    local log
    if log=$("$cc" "$@" "${common[@]}" "${inc[@]}" "$file" 2>&1); then
        echo "OK   $config $file"
    else
        echo "FAIL $config $file"
        printf '%s\n' "$log" | grep -E 'error|fatal' | head -5 | cut -c1-300
        status=1
    fi
}

# The two shims, and the test that runs the wall below them (d3d12_vulkan/tests/xs_wall_test.cpp: a Simulator program, here only
# checked to compile against the phone's SDK).
for f in d3d12_vulkan/shims/d3d12_xs.cpp d3d12_vulkan/shims/d3d12_xs_device.cpp d3d12_vulkan/shims/xbox_present.cpp d3d12_vulkan/tests/xs_wall_test.cpp; do
    check ios-arm64 "$f" "$ios_clang" -isysroot "$ios_sdk" -target arm64-apple-ios18.0 \
        -DGTA6RT_HOST_ARCH_arm64=1 -DGTA6RT_ISA_BACKEND_FEXCORE=1
done
# The same test with its extras phase (command allocator, list and queue behind the proxies: findings, not promises).
check ios-arm64-extras d3d12_vulkan/tests/xs_wall_test.cpp "$ios_clang" -isysroot "$ios_sdk" -target arm64-apple-ios18.0 \
    -DGTA6RT_HOST_ARCH_arm64=1 -DGTA6RT_ISA_BACKEND_FEXCORE=1 -DXS_WALL_EXTRAS=1
exit $status
