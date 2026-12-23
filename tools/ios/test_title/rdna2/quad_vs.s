; The rectangle in s10 to s13 (left, bottom, right, top) as two triangles.
v_mov_b32_e32 v1, 0x16                  ; the corners 1, 2 and 4 are right
v_mov_b32_e32 v2, 0x34                  ; the corners 2, 4 and 5 are at the top
v_lshrrev_b32_e32 v1, v0, v1
v_lshrrev_b32_e32 v2, v0, v2
v_and_b32_e32 v1, 1, v1
v_and_b32_e32 v2, 1, v2
v_cvt_f32_u32_e32 v1, v1
v_cvt_f32_u32_e32 v2, v2
v_sub_f32_e32 v3, 1.0, v2
v_sub_f32_e64 v4, s12, s10
v_sub_f32_e64 v5, s13, s11
v_mul_f32_e32 v4, v4, v1
v_mul_f32_e32 v5, v5, v2
v_add_f32_e32 v4, s10, v4
v_add_f32_e32 v5, s11, v5
v_mov_b32_e32 v6, 0.5
v_mov_b32_e32 v7, 1.0
exp pos0 v4, v5, v6, v7 done
exp param0 v1, v3, off, off
s_endpgm
