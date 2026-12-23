; A vertex shader fed by an input layout: the call fetches the position into v4 to v6 and the coordinates into v8 and v9.
s_swappc_b64 s[30:31], s[30:31]
v_mov_b32_e32 v10, 1.0
v_mul_f32_e32 v5, s8, v5
exp pos0 v4, v5, v6, v10 done
exp param0 v8, v9, v10, v10
s_endpgm
