; Half-precision arithmetic, one half and both at a time, the mixed multiply-adds and the conversions, in waves of 64 lanes.
; s0 is the buffer all is written to.
s_mov_b32 m0, -1
s_lshl_b32 s18, s16, 6
v_add_nc_u32_e32 v3, s18, v0
v_mul_lo_u32 v4, 0x9e3779b1, v3
v_mul_lo_u32 v5, 0x3c6ef372, v3
v_lshrrev_b32_e32 v6, 16, v4
v_and_b32_e32 v7, 0xffff, v5
v_cvt_f32_u32_e32 v6, v6
v_cvt_f32_u32_e32 v7, v7
v_mul_f32_e32 v6, 0x37800000, v6
v_mul_f32_e32 v7, 0x37800000, v7
v_cvt_pkrtz_f16_f32_e64 v8, v6, v7
v_cvt_f16_f32_e32 v9, v6
v_cvt_f16_f32_e32 v10, v7
v_pack_b32_f16 v9, v9, v10
s_mov_b32 s19, 0
.Lturn:
v_readfirstlane_b32 s20, v8
v_mov_b32_e32 v10, s20
v_pk_fma_f16 v11, v8, v9, v10 op_sel:[0,1,0] op_sel_hi:[1,0,1]
v_pk_mul_f16 v11, 0x38003800, v11 op_sel_hi:[1,1]
v_pk_add_f16 v8, v8, v11 neg_lo:[0,1] neg_hi:[0,1]
v_pk_max_f16 v9, v9, v8 op_sel:[0,1] op_sel_hi:[1,0]
v_pk_min_f16 v9, 0x3c003c00, v9 op_sel_hi:[1,1]
v_fma_f16 v12, v8, -v9, 1.0
v_fma_mixlo_f16 v13, v8, v9, v12 op_sel_hi:[1,1,1]
v_fma_mixhi_f16 v13, v9, |v8|, v12 op_sel:[1,1,0] op_sel_hi:[1,1,1]
v_fma_mix_f32 v14, v13, v6, v12 op_sel_hi:[1,0,1]
v_add_f16_e32 v12, v12, v13
v_mul_f16_e32 v12, 0.5, v12
v_med3_f16 v12, v12, v8, v9 op_sel:[0,1,0,0]
v_fmac_f16_e32 v12, v13, v9
v_cvt_f32_f16_e32 v15, v12
v_mad_f32 v15, v15, v6, v14
v_cmp_class_f32_e64 vcc, v15, 0x1f8
v_cndmask_b32_e32 v15, 0, v15, vcc
v_med3_f32 v15, v15, 0, 1.0
v_mul_f32_e32 v18, 0x42f6e979, v14
v_fract_f32_e32 v19, v18
v_cvt_flr_i32_f32_e32 v20, v18
v_cvt_u32_f32_e32 v21, v18
v_floor_f32_e32 v18, v18
v_cvt_i32_f32_e32 v18, v18
v_add3_u32 v18, v18, v20, v21
v_xor_b32_e32 v5, v5, v18
v_med3_f16 v12, 1.0, v12, 0
v_add_f32_e32 v14, v14, v19
v_cvt_pknorm_u16_f32 v16, v15, v14
v_cvt_pknorm_i16_f32 v17, v14, v15
v_cvt_pkrtz_f16_f32_e64 v8, v15, v14
v_xor_b32_e32 v8, v8, v16
v_and_b32_e32 v8, 0x3bff3bff, v8
v_xor_b32_e32 v5, v5, v17
v_cmp_gt_f16_e64 s[24:25], v12, v8
v_cndmask_b32_e64 v9, v9, v11, s[24:25]
s_add_u32 s19, s19, 1
s_cmp_lt_u32 s19, 4
s_cbranch_scc1 .Lturn
v_xor_b32_e32 v5, v5, v8
v_xor_b32_e32 v5, v5, v9
buffer_store_dword v5, v3, s[0:3], 0 idxen
s_endpgm
