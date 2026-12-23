; 64 threads hand each other a number through group memory, and the first one's through a register: s8 is the table of images.
s_mov_b32 m0, -1
v_lshlrev_b32_e32 v1, 2, v0
v_cvt_f32_u32_e32 v2, v0
ds_write_b32 v1, v2
s_barrier
v_xor_b32_e32 v1, 0xfc, v1
ds_read_b32 v3, v1
s_waitcnt lgkmcnt(0)
v_readfirstlane_b32 s18, v3
v_cvt_f32_u32_e32 v4, s18
v_add_f32_e32 v4, v3, v4
v_mbcnt_lo_u32_b32 v5, exec_lo, 0
v_mbcnt_hi_u32_b32 v5, exec_hi, v5
v_cvt_f32_u32_e32 v5, v5
s_mov_b32 s0, s8
s_mov_b32 s1, 0
s_load_dwordx8 s[20:27], s[0:1], 0x0
s_lshl_b32 s2, s16, 6
v_add_nc_u32_e32 v6, s2, v0
v_mov_b32_e32 v7, 0
v_mov_b32_e32 v8, 1.0
v_mov_b32_e32 v9, v4
v_mov_b32_e32 v10, v5
v_mov_b32_e32 v11, v8
s_waitcnt lgkmcnt(0)
image_store v[8:11], v[6:7], s[20:27] dmask:0xf dim:SQ_RSRC_IMG_2D unorm glc
s_endpgm
