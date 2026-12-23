; Texture s14 of the table at s16, through a bilinear, clamping sampler that is written in the program.
s_mov_b32 s2, exec_lo
s_wqm_b32 exec_lo, exec_lo
v_interp_p1_f32_e32 v2, v0, attr0.x
v_interp_p2_f32_e32 v2, v1, attr0.x
v_interp_p1_f32_e32 v3, v0, attr0.y
v_interp_p2_f32_e32 v3, v1, attr0.y
s_lshl_b32 s0, s14, 5
s_add_u32 s0, s16, s0
s_mov_b32 s1, 0
s_load_dwordx8 s[20:27], s[0:1], 0x0
s_mov_b32 s28, 0x92
s_mov_b32 s29, 0xfff000
s_mov_b32 s30, 0x500000
s_mov_b32 s31, 0
image_sample v[4:7], v[2:3], s[20:27], s[28:31] dmask:0xf dim:SQ_RSRC_IMG_2D
s_waitcnt vmcnt(0)
s_mov_b32 exec_lo, s2
exp mrt0 v4, v5, v6, v7 done vm
s_endpgm
