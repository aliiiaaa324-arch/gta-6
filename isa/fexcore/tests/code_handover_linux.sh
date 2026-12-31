#!/bin/bash
# Builds the vendored FEXCore for arm64 Linux and runs code_handover_test on it with several sizes of code memory.
#   code_handover_linux.sh BUILD_DIR        on an arm64 machine with clang, cmake and ninja
# On another machine these come from the environment: CMAKE_TOOLCHAIN_FILE, CXXFLAGS and RUN (for example "qemu-aarch64 -cpu max").
set -euo pipefail
isa="$(cd "$(dirname "$0")/.." && pwd)"
fex="$(cd "$isa/../../third_party/fex/src" && pwd)"
build="${1:?BUILD_DIR}"
export CC="${CC:-clang}" CXX="${CXX:-clang++}"
mkdir -p "$build"

cmake -S "$fex" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_SCAN_FOR_MODULES=OFF \
    -DENABLE_LTO=OFF -DENABLE_JEMALLOC_GLIBC_ALLOC=OFF -DENABLE_FEX_ALLOCATOR=OFF -DENABLE_CCACHE=OFF -DENABLE_GDB_SYMBOLS=OFF \
    -DENABLE_OFFLINE_TELEMETRY=OFF -DBUILD_TESTING=OFF -DBUILD_FEXCONFIG=OFF -DBUILD_THUNKS=OFF -DTUNE_CPU=none \
    -DOVERRIDE_VERSION=FEX-3ee2539-gta6rt -DOVERRIDE_HASH=3ee25399232a6431c77c6314c437ea523ec29d0c > "$build/configure.log" 2>&1 \
    || { tail -n 40 "$build/configure.log"; exit 1; }
cmake --build "$build" --target FEXCore FEXCore_Base JemallocDummy fmt xxhash softfloat_3e cephes_128bit > "$build/build.log" 2>&1 \
    || { grep -E "error|FAILED" "$build/build.log" | head -n 40; exit 1; }

# shellcheck disable=SC2086
"$CXX" -std=c++20 -O1 -g -Wall -Wextra -Werror -fno-strict-aliasing -DARCHITECTURE_arm64=1 -DFEX_DISABLE_TELEMETRY=1 ${CXXFLAGS:-} \
    -isystem "$fex/FEXCore/include" -isystem "$build/include" -isystem "$fex/External/fmt/include" \
    -isystem "$fex/External/unordered_dense/include" -isystem "$fex/FEXHeaderUtils" \
    "$isa/tests/code_handover_test.cpp" -o "$build/code_handover_test" \
    -Wl,--start-group \
    "$build/FEXCore/Source/libFEXCore.a" "$build/FEXCore/Source/libFEXCore_Base.a" "$build/FEXCore/Source/libJemallocDummy.a" \
    "$build/External/fmt/libfmt.a" "$build/External/xxhash/cmake_unofficial/libxxhash.a" \
    "$build/External/SoftFloat-3e/libsoftfloat_3e.a" "$build/External/cephes/libcephes_128bit.a" \
    -Wl,--end-group -lpthread -ldl

# buffer KiB, buffers, compiling threads, sleeping threads, buffers to use up
for config in "1024 3 4 12 20" "512 2 2 20 20" "2048 3 8 30 10"; do
    # shellcheck disable=SC2086
    ${RUN:-} "$build/code_handover_test" $config
done

# The disk cache ("Keep translated code"), twice over one folder: the second run must take code from it, with the same results.
cache="$(mktemp -d)"
for run in first second; do
    # shellcheck disable=SC2086
    CODE_CACHE="$cache" ${RUN:-} "$build/code_handover_test" 1024 3 4 12 6 | tee "$build/cache-$run.log"
done
# "code cache: H blocks came from it, T were translated"
new="$(awk '/^code cache:/ {print $8}' "$build/cache-first.log")"
kept="$(awk '/^code cache:/ {print $3}' "$build/cache-second.log")"
[ "${new:-0}" -ge 1 ] || { echo "nothing was translated on the first run"; exit 1; }
[ "${kept:-0}" -ge 40 ] || { echo "the second run took only ${kept:-0} blocks from the cache"; exit 1; }
rm -rf "$cache"
