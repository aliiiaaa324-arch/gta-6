; A pixel shader that reads four constants written behind its own code.
s_getpc_b64 s[0:1]
.Lhere:
s_add_u32 s0, s0, .Ltable-.Lhere
s_addc_u32 s1, s1, 0
s_load_dwordx4 s[4:7], s[0:1], 0x0
v_interp_p1_f32_e32 v2, v0, attr0.x
v_interp_p2_f32_e32 v2, v1, attr0.x
v_interp_p1_f32_e32 v3, v0, attr0.y
v_interp_p2_f32_e32 v3, v1, attr0.y
v_add_f32_e32 v2, v2, v3
s_waitcnt lgkmcnt(0)
v_mul_f32_e32 v3, s4, v2
v_mul_f32_e32 v4, s5, v2
v_mul_f32_e32 v5, s6, v2
v_mov_b32_e32 v6, s7
exp mrt0 v3, v4, v5, v6 done vm
s_endpgm
.Ltable:
.long 0x3f800000, 0x3f000000, 0x3e800000, 0x3f800000
