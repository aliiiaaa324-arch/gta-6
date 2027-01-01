# Settings of the phone (host/src/ios_metal_route.h), without its paths.
PKG="$PWD/tools/ios/test_title/package"
export GTA6RT_GPU=metal GTA6RT_METAL_DEFAULTS=off LEONIDA_SHADERS="$PKG/shaders/apple/spirv"
export GTA6RT_METAL_SHADER_MANIFEST="$PKG/shaders/apple/metal/runs/main/manifest.tsv"
export LEONIDA_XMEM_POOL_GIB=6 GTA6RT_XMEM_POOL_VIRTUAL_GIB=4 GTA6RT_METAL_SUBMIT_AHEAD=1 GTA6RT_METAL_TEXTURE_TRIM=2 LEONIDA_PRESENT_UNCAP=1
export GTA6RT_METAL_CB_ABORT_MS=45000 GTA6RT_METAL_GPU_TIME_S=2 GTA6RT_METAL_WAIT_WRITER=10000

play() {   # play NAME SCENE FRAMES [SECONDS-OF-PROFILE]
  local RUN="$RUNNER_TEMP/play/$1"; rm -rf "$RUN"; mkdir -p "$RUN/mem" "$RUN/saves" "$RUN/archive"
  GTA6RT_METAL_ARCHIVE_DIR="$RUN/archive" GTA6RT_XMEM_POOL_DIR="$RUN/mem" GTA6RT_METAL_ARENA_DIR="$RUN/mem" \
    LEONIDA_SAVE_DIR="$RUN/saves" /usr/bin/time -l "$BIN" --no-reexec --seh dispatch --package "$PKG" --exe "$PKG/test_title.exe" --run-dir "$RUN" \
    --hidden-window --title-watchdog off --watchdog "${W:-90}" -- scene=$2 frames=$3 > "$RUN/log" 2>&1 &
  local pid=$!
  if [ -n "$4" ]; then
    sleep "${WARM:-8}"
    local child; child=$(pgrep -P $pid | head -1)
    ps -M -p $child > "out/$1.threads" 2>&1
    sudo -n sample $child "$4" 1 -mayDie -file "out/$1.sample" > "out/$1.sample-note" 2>&1
    sudo -n chmod a+r "out/$1.sample"
  fi
  wait $pid
  local code=$?
  # The processor time of the whole process for each picture: the start is in it, the waiting is not.
  local cpu; cpu=$(awk -v n="$3" '$2=="real"&&$4=="user"{printf "%.2f ms of processor a picture, %.2f ms on the clock", ($3+$5)*1000/n, $1*1000/n}' "$RUN/log")
  echo "$1: exit $code $cpu | $(grep -a -o 'replay [0-9.]* ms, execute [0-9.]* ms' "$RUN/log" | tail -1) | $(grep -o '[0-9.]* frames/s' "$RUN/log" | tr '\n' ' ') | $(grep -o '[0-9.]* ms a frame |' "$RUN/log" | tr '\n' ' ')" | tee -a out/rates.log
  grep -a 'submit phases' "$RUN/log" | tail -2 | cut -c1-420 | sed "s/^/    /" | tee -a out/rates.log
  cut -c1-700 "$RUN/log" | head -700 > "out/$1.log"
}
