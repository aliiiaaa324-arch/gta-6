; A triangle that covers the screen, from the vertex number (v0) alone.
v_lshlrev_b32_e32 v1, 1, v0
v_and_b32_e32 v1, 2, v1
v_and_b32_e32 v2, 2, v0
v_cvt_f32_u32_e32 v1, v1
v_cvt_f32_u32_e32 v2, v2
v_add_f32_e32 v4, v1, v1
v_add_f32_e32 v5, v2, v2
v_add_f32_e32 v4, -1.0, v4
v_add_f32_e32 v5, -1.0, v5
v_mov_b32_e32 v6, 0.5
v_mov_b32_e32 v7, 1.0
exp pos0 v4, v5, v6, v7 done
exp param0 v1, v2, off, off
s_endpgm
