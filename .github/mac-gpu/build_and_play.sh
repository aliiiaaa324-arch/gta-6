#!/bin/bash
which ninja > /dev/null || brew install ninja
DEVELOPER_DIR=$(ls -d /Applications/Xcode_26*.app | sort -V | tail -1)/Contents/Developer; export DEVELOPER_DIR
rm -rf "$RUNNER_TEMP/play" shots; mkdir -p "$RUNNER_TEMP/play" shots
# The Metal layer by itself first: its tests, and what the order by stages is worth.
[ -f build/metal/build.ninja ] || cmake -S metal -B build/metal -G Ninja -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_BUILD_TYPE=Release > configure-metal.log 2>&1 || tail -30 configure-metal.log
if cmake --build build/metal -- -k 0 > build-metal.log 2>&1; then tail -1 build-metal.log; else echo "METAL TESTS: BUILD FAILED"; grep -E -A8 "error:|Undefined|ld: " build-metal.log | cut -c1-500 | head -80; fi
T=$(dirname "$(find build/metal -name metal_test_stage_order -type f | head -1)")
one() { n=$1; shift; (perl -e 'alarm 100; exec @ARGV' "$@" > "shots/$n.log" 2>&1; echo "== $n: exit $? | $(grep -E 'FAIL|passed|failed|ok' "shots/$n.log" | tail -1 | cut -c1-200)"); }
one stage_order "$T/metal_test_stage_order"
grep "times as fast" shots/stage_order.log
MTL_DEBUG_LAYER=1 STAGE_ORDER_FRAMES=2 one stage_order_checked "$T/metal_test_stage_order"
for w in stages same_list two_executes placed placed_gap placed_target_order bindless wait_split; do one "hazards_$w" "$T/metal_test_hazards" --only $w --iterations 40; done
for t in device compute draw2 prepass_hoist present2 triangle rect_list copy_fill plane; do one "t_$t" "$T/metal_test_$t"; done
[ "${ENGINE:-1}" = 1 ] || exit 0
if [ ! -f build/mac/build.ninja ]; then
  xcodebuild -version; sw_vers; sysctl -n machdep.cpu.brand_string hw.memsize hw.ncpu
  cmake -S . -B build/mac -G Ninja -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PROJECT_TOP_LEVEL_INCLUDES="$PWD/d3d12_metal/superbuild/attach.cmake" \
    -DGTA6RT_METAL_TESTS=OFF -DGTA6RT_GDK_TESTS=OFF -DGTA6RT_MEDIA_TESTS=OFF -DGTA6RT_AUDIO_OUT_TESTS=OFF > configure.log 2>&1 || tail -40 configure.log
fi
# What there is so far does not wait for the long build.
cp "$RUNNER_TEMP/session.log" shots/session.log 2>/dev/null; bash .github/mac-gpu/publish.sh
if ! cmake --build build/mac --target gta6rt -- -k 0 > build.log 2>&1; then
  echo "BUILD FAILED"; grep -E -A8 "^FAILED:|error:|Undefined|ld: |duplicate symbol" build.log | cut -c1-600 | head -150; exit 1
fi
tail -1 build.log
export BIN="$PWD/$(find build/mac -name gta6rt -type f -perm -u+x | head -1)"
codesign --force --sign - "$BIN"
bash .github/mac-gpu/play.sh
