#!/bin/bash
which ninja > /dev/null || brew install ninja
DEVELOPER_DIR=$(ls -d /Applications/Xcode_26*.app | sort -V | tail -1)/Contents/Developer; export DEVELOPER_DIR
if [ ! -f build/mac/build.ninja ]; then
  xcodebuild -version; sw_vers; sysctl -n machdep.cpu.brand_string hw.memsize hw.ncpu
  cmake -S . -B build/mac -G Ninja -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PROJECT_TOP_LEVEL_INCLUDES="$PWD/d3d12_metal/superbuild/attach.cmake" \
    -DGTA6RT_METAL_TESTS=OFF -DGTA6RT_GDK_TESTS=OFF -DGTA6RT_MEDIA_TESTS=OFF -DGTA6RT_AUDIO_OUT_TESTS=OFF > configure.log 2>&1 || tail -40 configure.log
fi
if ! cmake --build build/mac --target gta6rt -- -k 0 > build.log 2>&1; then
  echo "BUILD FAILED"; grep -E -A8 "^FAILED:|error:|Undefined|ld: |duplicate symbol" build.log | cut -c1-600 | head -150; exit 1
fi
tail -1 build.log
