# The processor at rest: passes further apart, a limit of 20 pictures; and what the translator's memory order costs.
export LEONIDA_COPY_THREADS=0
W=120 play kfirst world 40
for i in 1 2 3; do
  W=150 play know_rhythm_$i rhythm 150
  W=150 GTA6RT_METAL_PASS_REST=1 play krest_rhythm_$i rhythm 150
  W=150 GTA6RT_FEX_TSO=0 play ktso0_rhythm_$i rhythm 150
  W=150 play know_load_$i load 300
  W=150 GTA6RT_METAL_PASS_REST=1 play krest_load_$i load 300
  W=150 LEONIDA_PRESENT_UNCAP=0 PORTBETA_TARGET_FPS=20 GTA6RT_METAL_PASS_REST=1 play kcool_load_$i load 300
  W=150 LEONIDA_PRESENT_UNCAP=0 PORTBETA_TARGET_FPS=15 GTA6RT_METAL_PASS_REST=1 play kcool15_load_$i load 300
  W=150 play know_world_$i world 300
  W=150 LEONIDA_PRESENT_UNCAP=0 PORTBETA_TARGET_FPS=20 GTA6RT_METAL_PASS_REST=1 play kcool_world_$i world 300
done
W=150 GTA6RT_FEX_MULTIBLOCK=0 play kmb0_rhythm rhythm 150
W=150 GTA6RT_METAL_PASS_REST=1 play kprofile rhythm 300 10
