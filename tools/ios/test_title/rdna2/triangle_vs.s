; A turning triangle with a colour at each corner: time in s8, width over height in s9.
v_cvt_f32_u32_e32 v1, v0
v_mul_f32_e32 v1, 0x3eaaaaab, v1        ; a third of a turn a corner
v_mov_b32_e32 v2, 0x3e12ad5d            ; 0.9 radians a second, in turns
v_fmac_f32_e32 v1, s8, v2
v_sin_f32_e32 v2, v1
v_cos_f32_e32 v3, v1
v_rcp_f32_e32 v4, s9
v_mul_f32_e32 v2, 0x3f1eb852, v2        ; 0.62
v_mul_f32_e32 v3, 0x3f1eb852, v3
v_mul_f32_e32 v4, v2, v4
v_add_f32_e32 v5, 0xbdf5c28f, v3        ; -0.12
v_mov_b32_e32 v6, 0.5
v_mov_b32_e32 v7, 1.0
v_mov_b32_e32 v8, 0x3dcccccd            ; 0.1
v_cmp_eq_u32_e32 vcc, 0, v0
v_cndmask_b32_e32 v9, v8, v7, vcc
v_cmp_eq_u32_e32 vcc, 1, v0
v_cndmask_b32_e32 v10, v8, v7, vcc
v_cmp_eq_u32_e32 vcc, 2, v0
v_cndmask_b32_e32 v11, v8, v7, vcc
v_mov_b32_e32 v12, 0x3f666666           ; 0.9
exp pos0 v4, v5, v6, v7 done
exp param0 v9, v10, v11, v12
s_endpgm
