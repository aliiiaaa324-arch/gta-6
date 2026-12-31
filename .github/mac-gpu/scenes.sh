for s in clear draw native texture memory compute threads burst levels all; do play $s 61 10 $s; done
W=90 play load 31 10 load
# As a rate, without pictures on the disk, with the order by stages and without, twice.
for r in 1 2; do
  W=60 GTA6RT_METAL_STAGE_ORDER=0 play load 401 400 load-rate-off$r
  W=60 GTA6RT_METAL_STAGE_ORDER=1 play load 401 400 load-rate-on$r
done
# Apple's own checks of every call.
export MTL_DEBUG_LAYER=1 MTL_DEBUG_LAYER_ERROR_MODE=nslog MTL_DEBUG_LAYER_WARNING_MODE=nslog
for s in draw texture compute levels all; do play $s 31 10 $s-checked; done
W=90 play load 11 10 load-checked
