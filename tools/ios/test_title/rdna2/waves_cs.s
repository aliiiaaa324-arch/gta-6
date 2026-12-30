; Coloured rings on the first image of the table at s13; time in s4, the group's place in s16 and s17, counted from the one in s6 and s7,
; the thread's in v0 and v1.
s_mov_b32 s0, s13
s_mov_b32 s1, 0
s_load_dwordx8 s[20:27], s[0:1], 0x0
s_add_u32 s2, s16, s6
s_add_u32 s3, s17, s7
v_lshl_add_u32 v2, s2, 3, v0
v_lshl_add_u32 v3, s3, 3, v1
v_cvt_f32_u32_e32 v4, v2
v_cvt_f32_u32_e32 v5, v3
v_mul_f32_e32 v4, 0x3c000000, v4        ; 1 / 128
v_mul_f32_e32 v5, 0x3c000000, v5
v_add_f32_e32 v4, -1.0, v4
v_add_f32_e32 v5, -1.0, v5
v_mul_f32_e32 v6, v4, v4                ; ring = sin(24 length(p) - 4 t)
v_fmac_f32_e32 v6, v5, v5
v_sqrt_f32_e32 v6, v6
v_mul_f32_e32 v6, 0x41c00000, v6        ; 24.0
v_mul_f32_e64 v7, s4, -4.0
v_add_f32_e32 v6, v6, v7
v_mul_f32_e32 v6, 0.15915494, v6
v_sin_f32_e32 v6, v6
v_add_f32_e32 v7, v5, v5                ; across = sin(9 x + 3 sin(2 y + t))
v_add_f32_e32 v7, s4, v7
v_mul_f32_e32 v7, 0.15915494, v7
v_sin_f32_e32 v7, v7
v_mul_f32_e32 v7, 0x40400000, v7        ; 3.0
v_mov_b32_e32 v8, 0x41100000            ; 9.0
v_fmac_f32_e32 v7, v4, v8
v_mul_f32_e32 v7, 0.15915494, v7
v_sin_f32_e32 v7, v7
v_add_f32_e32 v6, v6, v7
v_mul_f32_e32 v6, 0x3fe66666, v6        ; 1.8
v_add_f32_e32 v7, 0x40066666, v6        ; 2.1
v_add_f32_e32 v8, 0x40866666, v6        ; 4.2
v_mul_f32_e32 v6, 0.15915494, v6
v_mul_f32_e32 v7, 0.15915494, v7
v_mul_f32_e32 v8, 0.15915494, v8
v_cos_f32_e32 v6, v6
v_cos_f32_e32 v7, v7
v_cos_f32_e32 v8, v8
v_mul_f32_e32 v6, 0.5, v6
v_mul_f32_e32 v7, 0.5, v7
v_mul_f32_e32 v8, 0.5, v8
v_add_f32_e32 v6, 0.5, v6
v_add_f32_e32 v7, 0.5, v7
v_add_f32_e32 v8, 0.5, v8
v_max_f32_e64 v4, |v4|, |v5|
v_mov_b32_e32 v9, 1.0                   ; a white frame at the edge
v_cmp_lt_f32_e32 vcc_lo, 0x3f7851ec, v4 ; 0.97
s_and_saveexec_b32 s2, vcc_lo
s_cbranch_execz .Linside
v_mov_b32_e32 v6, 1.0
v_mov_b32_e32 v7, 1.0
v_mov_b32_e32 v8, 1.0
.Linside:
s_mov_b32 exec_lo, s2
image_store v[6:9], v[2:3], s[20:27] dmask:0xf dim:SQ_RSRC_IMG_2D unorm glc
s_endpgm
