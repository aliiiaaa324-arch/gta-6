; A dark gradient with a grid and a glowing wave that moves with the time in s8; s9 is the width over the height.
v_interp_p1_f32_e32 v2, v0, attr0.x
v_interp_p2_f32_e32 v2, v1, attr0.x
v_interp_p1_f32_e32 v3, v0, attr0.y
v_interp_p2_f32_e32 v3, v1, attr0.y
v_mul_f32_e32 v4, 0x3e8f5c29, v3        ; 0.28
v_mul_f32_e32 v5, 0x3d4ccccd, v3        ; 0.05
v_mul_f32_e32 v6, 0x3e3851ec, v3        ; 0.18
v_add_f32_e32 v4, 0x3ca3d70a, v4        ; 0.02
v_add_f32_e32 v5, 0x3d4ccccd, v5        ; 0.05
v_add_f32_e32 v6, 0x3e23d70a, v6        ; 0.16
v_mul_f32_e32 v7, s9, v2                ; the grid: 16 cells across at 16:9, 9 down
v_mul_f32_e32 v7, 0x41100000, v7        ; 9.0
v_mul_f32_e32 v8, 0x41100000, v3
v_fract_f32_e32 v7, v7
v_fract_f32_e32 v8, v8
v_add_f32_e32 v7, -0.5, v7
v_add_f32_e32 v8, -0.5, v8
v_max_f32_e64 v7, |v7|, |v8|
v_cmp_le_f32_e32 vcc, 0x3ef5c28f, v7    ; 0.48
v_mov_b32_e32 v8, 0x3d4ccccd            ; 0.05
v_cndmask_b32_e32 v7, 0, v8, vcc
v_add_f32_e32 v4, v4, v7
v_add_f32_e32 v5, v5, v7
v_add_f32_e32 v6, v6, v7
v_mul_f32_e32 v7, 0x41100000, v2        ; the wave: 0.22 + 0.05 sin(9 u + t)
v_add_f32_e32 v7, s8, v7
v_mul_f32_e32 v7, 0.15915494, v7
v_sin_f32_e32 v7, v7
v_mul_f32_e32 v7, 0x3d4ccccd, v7        ; 0.05
v_add_f32_e32 v7, 0x3e6147ae, v7        ; 0.22
v_sub_f32_e32 v7, v3, v7
v_mul_f32_e64 v7, |v7|, -4.0
v_mul_f32_e32 v7, 0x41ad1f97, v7        ; exp(-60 x) = 2^(-86.5617 x)
v_exp_f32_e32 v7, v7
v_mov_b32_e32 v8, 0x3dcccccd            ; 0.10
v_mov_b32_e32 v9, 0x3e6147ae            ; 0.22
v_mov_b32_e32 v10, 0x3e99999a           ; 0.30
v_fmac_f32_e32 v4, v7, v8
v_fmac_f32_e32 v5, v7, v9
v_fmac_f32_e32 v6, v7, v10
v_mov_b32_e32 v7, 1.0
exp mrt0 v4, v5, v6, v7 done vm
s_endpgm
