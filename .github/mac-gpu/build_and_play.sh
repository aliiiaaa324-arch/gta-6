#!/bin/bash
# The engine that an earlier turn of this session has built: the load scene as a rate, in turns with and without the order by stages.
rm -rf shots; mkdir -p shots
export BIN="$PWD/$(find build/mac -name gta6rt -type f -perm -u+x | head -1)"
PKG="$PWD/tools/ios/test_title/package"
export GTA6RT_GPU=metal GTA6RT_METAL_DEFAULTS=off LEONIDA_SHADERS="$PKG/shaders/apple/spirv"
export GTA6RT_METAL_SHADER_MANIFEST="$PKG/shaders/apple/metal/runs/main/manifest.tsv"
export LEONIDA_XMEM_POOL_GIB=6 GTA6RT_XMEM_POOL_VIRTUAL_GIB=4 GTA6RT_METAL_SUBMIT_AHEAD=1 GTA6RT_METAL_TEXTURE_TRIM=2 LEONIDA_PRESENT_UNCAP=1
export GTA6RT_METAL_CB_ABORT_MS=45000 GTA6RT_METAL_GPU_TIME_S=2
for r in 1 2 3 4 5 6 7 8; do for o in 0 1; do
  RUN="$RUNNER_TEMP/play/rate-$o-$r"; rm -rf "$RUN"; mkdir -p "$RUN/mem" "$RUN/saves" "$RUN/archive"
  GTA6RT_METAL_STAGE_ORDER=$o GTA6RT_METAL_ARCHIVE_DIR="$RUN/archive" GTA6RT_XMEM_POOL_DIR="$RUN/mem" GTA6RT_METAL_ARENA_DIR="$RUN/mem" \
    LEONIDA_SAVE_DIR="$RUN/saves" "$BIN" --no-reexec --seh dispatch --package "$PKG" --exe "$PKG/test_title.exe" --run-dir "$RUN" \
    --hidden-window --title-watchdog off --watchdog 60 -- scene=load frames=240 > "$RUN/log" 2>&1
  echo "order $o turn $r: exit $? $(grep -o '[0-9.]* frames/s' "$RUN/log" | tr '\n' ' ') | $(grep -o '[0-9.]* ms a frame |' "$RUN/log" | tr '\n' ' ')" | tee -a shots/rates.log
  cut -c1-600 "$RUN/log" | head -400 > "shots/rate-$o-$r.log"
done; done
