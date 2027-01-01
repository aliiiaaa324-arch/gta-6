# The frame rate limit: what a picture waits for, the turns as they were and as they are now.
export LEONIDA_COPY_THREADS=0 GTA6RT_METAL_PASS_REST=1
W=120 LEONIDA_PRESENT_UNCAP=1 play pfirst world 40
for i in 1 2; do
  W=150 LEONIDA_PRESENT_UNCAP=1 play pfree_load_$i load 200
  for fps in 20 30; do
    export LEONIDA_PRESENT_UNCAP=0 PORTBETA_TARGET_FPS=$fps
    W=150 PROBE_OLD_TURNS=1 play pold${fps}_load_$i load 200
    W=150 play pnew${fps}_load_$i load 200
    W=150 PROBE_ONE_REFRESH=1 play pnew1r${fps}_load_$i load 200
  done
  PORTBETA_TARGET_FPS=steady W=150 play psteady_load_$i load 200
  PORTBETA_TARGET_FPS=20 W=150 PROBE_OLD_TURNS=1 play pold20_world_$i world 200
  PORTBETA_TARGET_FPS=20 W=150 play pnew20_world_$i world 200
done
