; 128 threads, two waves of 64 lanes: a turn for each number the lanes have, a count of lanes below, the row's next lane.
; s0 is the buffer all is written to.
s_mov_b32 m0, -1
s_lshl_b32 s20, s16, 7
v_add_nc_u32_e32 v1, s20, v0
v_lshrrev_b32_e32 v2, 3, v1
v_xor_b32_e32 v2, v2, v1
v_and_b32_e32 v2, 7, v2
v_mov_b32_e32 v4, 0
s_mov_b64 s[24:25], exec
.Lturn:
v_readfirstlane_b32 s22, v2
v_cmp_eq_u32_e32 vcc, s22, v2
s_and_saveexec_b64 s[26:27], vcc
s_mul_i32 s23, s22, 0x9e3779b1
v_mul_lo_u32 v5, v1, s23
v_xor_b32_e32 v4, v4, v5
s_xor_b64 exec, exec, s[26:27]
s_cbranch_execnz .Lturn
s_mov_b64 exec, s[24:25]
v_cmp_gt_u32_e64 s[28:29], v4, s22
s_bcnt1_i32_b64 s30, s[28:29]
v_mbcnt_lo_u32_b32 v6, s28, 0
v_mbcnt_hi_u32_b32 v6, s29, v6
v_mov_b32_dpp v7, v4 row_ror:1 row_mask:0xf bank_mask:0xf
v_mad_u32_u24 v4, v6, s30, v7
buffer_store_dword v4, v1, s[0:3], 0 idxen
s_endpgm
