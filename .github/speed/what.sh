# The frame rate limit: how late a wait for the turn ends, and what makes it end in time.
export LEONIDA_COPY_THREADS=0 GTA6RT_METAL_PASS_REST=1 LEONIDA_PRESENT_UNCAP=0 PORTBETA_TARGET_FPS=20
W=120 play qfirst load 60
for i in 1 2; do
  W=120 play qasis_$i load 200
  W=120 PROBE_WAIT=t play qthread_$i load 200
  W=120 PROBE_WAIT=a play qactivity_$i load 200
  W=120 PROBE_WAIT=p play qprogram_$i load 200
  W=120 PROBE_WAIT=a PORTBETA_TARGET_FPS=steady play qactsteady_$i load 200
done
