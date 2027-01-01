# A list asked for with the interfaces a console title names (tools/ios/test_title): with the fix, with the translator's answer alone, and with neither.
look() {
  for scene in threads compute all; do
    export LEONIDA_PRESENT_DUMP="$RUNNER_TEMP/dump-$1-$scene,10"; rm -rf "$RUNNER_TEMP/dump-$1-$scene"; mkdir -p "$RUNNER_TEMP/dump-$1-$scene"
    W=60 play "$1-$scene" "$scene" 91
    { grep -a -E "host code called|fatal|SIGBUS|slot 73|test title: (FAILED|PASSED)" "$RUNNER_TEMP/play/$1-$scene/log" | cut -c1-330 | sort | uniq -c
      python3 -I -B tools/ios/test_title/check_frames.py "$scene" "$RUNNER_TEMP/dump-$1-$scene" 2>&1 | tail -12; } | tee -a out/rates.log
  done
}
look fixed
git show 7d1b4be:d3d12_vulkan/shims/d3d12_xs_device.cpp > d3d12_vulkan/shims/d3d12_xs_device.cpp
bash .github/speed/build.sh && codesign --force --sign - "$BIN" && look answered
git show 7d1b4be:isa/fexcore/fexcore_backend.cpp > isa/fexcore/fexcore_backend.cpp
bash .github/speed/build.sh && codesign --force --sign - "$BIN" && look before
git checkout -q -- .
