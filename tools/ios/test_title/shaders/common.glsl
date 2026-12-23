// What every shader of the test title starts with (build.py puts it in front): the form the game's translated shaders have.
// The stage's user registers are push constants: the root arguments begin at register 8 (vertex, pixel) or 4 (compute), and
// registers 32 and 33 hold the GPU address the title's memory starts at.
#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
layout(push_constant) uniform UserData { uint s[36]; } user_data;
layout(buffer_reference, std430, buffer_reference_align = 4) readonly buffer Words { uint w[]; };

float seconds() { return uintBitsToFloat(user_data.s[ROOT]); }
float aspect() { return uintBitsToFloat(user_data.s[ROOT + 1]); }
vec4 rect() { return uintBitsToFloat(uvec4(user_data.s[ROOT + 2], user_data.s[ROOT + 3], user_data.s[ROOT + 4], user_data.s[ROOT + 5])); }
uint texture_index() { return user_data.s[ROOT + 6]; }
