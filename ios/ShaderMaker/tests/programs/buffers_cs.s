; Every way to read a buffer whose descriptor is only known at run time: whole dwords, by its format, bytes, constants.
; s0 is the buffer all is written to, s4 the one that is read; its words change from turn to turn.
s_mov_b32 m0, -1
s_lshl_b32 s18, s16, 6
v_add_nc_u32_e32 v3, s18, v0
v_mov_b32_e32 v4, 0
v_mov_b32_e32 v5, v3
s_mov_b32 s19, 0
.Lturn:
s_and_b32 s8, s19, 3
s_add_u32 s20, s4, s8
s_and_b32 s21, s5, 0xffff
s_lshl_b32 s8, s19, 18
s_or_b32 s21, s21, s8
s_add_u32 s22, s6, s19
s_lshl_b32 s8, s19, 12
s_xor_b32 s23, s7, s8
s_lshl_b32 s8, s19, 28
s_xor_b32 s23, s23, s8
v_and_b32_e32 v8, 31, v5
v_and_b32_e32 v9, 60, v5
buffer_load_dword v10, v8, s[20:23], 0 idxen
buffer_load_dwordx3 v[11:13], v[8:9], s[20:23], s19 idxen offen offset:4
buffer_load_dwordx4 v[14:17], v9, s[20:23], 0 offen
buffer_load_format_x v18, v8, s[20:23], 0 idxen
buffer_load_format_xyzw v[19:22], v8, s[20:23], 0 idxen offset:3
buffer_load_format_d16_xyz v[23:24], v9, s[20:23], 0 offen
buffer_load_ushort v25, v9, s[20:23], 0 offen offset:2
s_buffer_load_dword s24, s[20:23], 0x40
s_buffer_load_dwordx8 s[32:39], s[20:23], s19 offset:0x20
s_waitcnt vmcnt(0)
v_xor3_b32 v4, v4, v10, v13
v_xor3_b32 v4, v4, v14, v17
v_xor3_b32 v4, v4, v18, v19
v_xor3_b32 v4, v4, v22, v24
v_xor3_b32 v4, v4, v25, v11
v_xor_b32_e32 v4, s24, v4
v_xor_b32_e32 v4, s39, v4
v_mul_lo_u32 v5, v4, 0x9e3779b1
s_add_u32 s19, s19, 1
s_cmp_lt_u32 s19, 128
s_cbranch_scc1 .Lturn
buffer_store_dwordx2 v[4:5], v3, s[0:3], 0 idxen
buffer_store_format_xy v[4:5], v3, s[0:3], 0 idxen offset:8
s_endpgm
