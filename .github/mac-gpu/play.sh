#!/bin/bash
PKG="$PWD/tools/ios/test_title/package"
export GTA6RT_GPU=metal GTA6RT_METAL_DEFAULTS=off LEONIDA_SHADERS="$PKG/shaders/apple/spirv"
export GTA6RT_METAL_SHADER_MANIFEST="$PKG/shaders/apple/metal/runs/main/manifest.tsv"
export LEONIDA_XMEM_POOL_GIB=6 GTA6RT_XMEM_POOL_VIRTUAL_GIB=4 GTA6RT_METAL_SUBMIT_AHEAD=1 GTA6RT_METAL_TEXTURE_TRIM=2 LEONIDA_PRESENT_UNCAP=1
export GTA6RT_METAL_CB_ABORT_MS=45000
play() {   # play SCENE FRAMES EVERY NAME
  RUN="$RUNNER_TEMP/play/$4"; mkdir -p "$RUN/dump" "$RUN/mem" "$RUN/saves" "$RUN/archive"
  local began=$SECONDS
  LEONIDA_PRESENT_DUMP="$RUN/dump,$3" GTA6RT_METAL_ARCHIVE_DIR="$RUN/archive" GTA6RT_XMEM_POOL_DIR="$RUN/mem" GTA6RT_METAL_ARENA_DIR="$RUN/mem" \
    LEONIDA_SAVE_DIR="$RUN/saves" "$BIN" --no-reexec --seh dispatch --package "$PKG" --exe "$PKG/test_title.exe" --run-dir "$RUN" \
    --hidden-window --title-watchdog off --watchdog "${W:-60}" -- scene=$1 frames=$2 > "$RUN/log" 2>&1
  local status=$?
  echo "==== $4: exit status $status after $((SECONDS - began)) s"
  grep -E "test title: |FATAL|misuse|crash\]|failed|uncaught|unsupported|Validation|-\[MTL" "$RUN/log" | grep -v " 0 refused" | cut -c1-240 | sort | uniq -c | sort -rn | head -14
  python3 -I -B tools/ios/test_title/check_frames.py "$1" "$RUN/dump" 2>&1 | tail -4
  last=$(ls "$RUN"/dump/*.png 2>/dev/null | tail -1); [ -n "$last" ] && cp "$last" "shots/$4.png"
  cut -c1-400 "$RUN/log" | head -1500 > "shots/$4.log"
}
. .github/mac-gpu/scenes.sh
