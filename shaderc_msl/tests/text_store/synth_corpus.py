"""A small shader corpus in make_game's layout, written from scratch (no game data): SHADERS/spirv/NAME.spv with index.json,
SHADERS/dxbc/NAME.dxbc where a tool reads one, and a pipeline list. The modules use what the translator's use: the contract's
bindless arrays and descriptor hash table at set 0, the push constants, one lane per mesh vertex and primitive.

  write(shaders_dir)           -> {name: stage}
  write_wave64(shaders_dir)    adds wave64 mesh shaders made by the real translator
  pairs()                      -> the pairs.json of tools/pipelines.py for it
"""
import json
import os
import shutil
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
GLSLANG = os.environ.get("SHADERC_GLSLANG", "glslangValidator")
SPIRV_AS = os.environ.get("SHADERC_SPIRV_AS", "spirv-as")

HEAD = """#version 460
#extension GL_EXT_nonuniform_qualifier : require
layout(push_constant) uniform UserData { uint s[36]; } user_data;
"""

BINDLESS = """
layout(set = 0, binding = 0) uniform texture2D images[];
layout(set = 0, binding = 1) uniform sampler samplers[];
layout(set = 0, binding = 2, std430) readonly buffer DescMap { uint w[]; } desc_map;
uint desc_lookup(uint w0, uint w1, uint w2, uint w3, uint w4, uint w5, uint w6, uint w7) {
    uint idx = 0u;
    uint h = (((((((((((((((2166136261u ^ w0) * 16777619u) ^ w1) * 16777619u) ^ w2) * 16777619u) ^ w3) * 16777619u) ^ w4)
             * 16777619u) ^ w5) * 16777619u) ^ w6) * 16777619u) ^ w7) * 16777619u;
    uint mask = desc_map.w[0];
    for (uint k = 0u; k < 8u; ++k) {
        uint b = ((h + k) & mask) * 10u;
        if (desc_map.w[b + 1u] == w0 && desc_map.w[b + 2u] == w1 && desc_map.w[b + 3u] == w2 && desc_map.w[b + 4u] == w3 &&
            desc_map.w[b + 5u] == w4 && desc_map.w[b + 6u] == w5 && desc_map.w[b + 7u] == w6 && desc_map.w[b + 8u] == w7) {
            idx = desc_map.w[b + 9u];
            break;
        }
    }
    return idx;
}
uint tsharp(uint i) {
    return desc_lookup(user_data.s[i], user_data.s[i + 1u], user_data.s[i + 2u], user_data.s[i + 3u], user_data.s[i + 4u],
                       user_data.s[i + 5u], user_data.s[i + 6u], user_data.s[i + 7u]);
}
uint ssharp(uint i) {
    return desc_lookup(user_data.s[i], user_data.s[i + 1u], user_data.s[i + 2u], user_data.s[i + 3u], ~0u, ~0u, ~0u, ~0u);
}
"""

VS = HEAD + """
layout(location = 0) out vec4 o_uv;
void main() {
    vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    o_uv = vec4(p, uintBitsToFloat(user_data.s[0]), 1.0);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
"""

PS_TEXTURE = HEAD + BINDLESS + """
layout(location = 0) in vec4 i_uv;
layout(location = 0) out vec4 o_color;
void main() { o_color = texture(sampler2D(images[tsharp(0u)], samplers[ssharp(8u)]), i_uv.xy); }
"""

PS_TWO = HEAD + """
layout(location = 0) in vec4 i_uv;
layout(location = 0) out vec4 o_color;
layout(location = 1) out vec4 o_weight;
void main() { o_color = i_uv; o_weight = i_uv.yxzw; }
"""

# Location 1 is what the translator writes for an integer SV_Target: the register's bits as a float vector.
PS_IDS = HEAD + """
layout(location = 0) in vec4 i_uv;
layout(location = 0) out vec4 o_color;
layout(location = 1) out vec4 o_id;
void main() { precise vec4 c = i_uv * i_uv + i_uv; o_color = c; o_id = uintBitsToFloat(uvec4(user_data.s[3], uint(gl_FragCoord.x), 7u, 0u)); }
"""

CS = HEAD + BINDLESS + """
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 8, rgba32f) uniform writeonly image2D out_images[];
void main() {
    vec4 c = textureLod(sampler2D(images[tsharp(0u)], samplers[ssharp(8u)]), vec2(gl_GlobalInvocationID.xy) / 64.0, 0.0);
    imageStore(out_images[tsharp(16u)], ivec2(gl_GlobalInvocationID.xy), c);
}
"""


def mesh(params, block=False):
    """SPIR-V assembly with the end the translator gives a mesh shader (rdna2spirv.py): lane t stages vertex t and primitive t in
    its own variables, then writes them at index t behind the counts. Here each group draws one row of a triangle strip.
    block: the form with a clip distance (position and distances in one block) and a render target layer."""
    P = range(params)
    outs = "".join(" %%ms_out_param%d" % i for i in P)
    a = ["OpCapability Shader", "OpCapability MeshShadingEXT", "OpCapability ClipDistance", "OpCapability ShaderLayer",
         'OpExtension "SPV_EXT_mesh_shader"',
         '%glsl = OpExtInstImport "GLSL.std.450"', "OpMemoryModel Logical GLSL450",
         'OpEntryPoint MeshEXT %main "main" %wgid %local_index %ms_counts %ms_cull ' +
         ("%ms_out_vtx" if block else "%ms_out_pos") + " %ms_prim_idx" + outs,
         "OpExecutionMode %main LocalSize 128 1 1", "OpExecutionMode %main OutputTrianglesEXT",
         "OpExecutionMode %main OutputVertices 128", "OpExecutionMode %main OutputPrimitivesEXT 128",
         "OpDecorate %wgid BuiltIn WorkgroupId", "OpDecorate %local_index BuiltIn LocalInvocationIndex",
         "OpDecorate %ms_prim_idx BuiltIn PrimitiveTriangleIndicesEXT",
         "OpDecorate %cull_t Block", "OpMemberDecorate %cull_t 0 BuiltIn CullPrimitiveEXT",
         "OpMemberDecorate %cull_t 0 PerPrimitiveEXT"]
    a += ["OpMemberDecorate %cull_t 1 BuiltIn Layer", "OpMemberDecorate %cull_t 1 PerPrimitiveEXT", "OpDecorate %vtx_t Block",
          "OpMemberDecorate %vtx_t 0 BuiltIn Position", "OpMemberDecorate %vtx_t 1 BuiltIn ClipDistance"] if block else \
         ["OpDecorate %ms_out_pos BuiltIn Position"]
    a += ["OpDecorate %%ms_out_param%d Location %d" % (i, i) for i in P]
    a += ["%void = OpTypeVoid", "%fn = OpTypeFunction %void", "%bool = OpTypeBool", "%uint = OpTypeInt 32 0",
          "%float = OpTypeFloat 32", "%v4float = OpTypeVector %float 4", "%v3uint = OpTypeVector %uint 3",
          "%true = OpConstantTrue %bool", "%false = OpConstantFalse %bool"]
    a += ["%%c%d = OpConstant %%uint %d" % (c, c) for c in (0, 1, 2, 10, 12, 20, 31, 128, 264, 511, 4095, 128 | 126 << 12)]
    a += ["%%f%d = OpConstant %%float %d" % (i, i) for i in range(params + 2)]
    a += ["%f_x = OpConstant %float 0.03125", "%f_y = OpConstant %float 0.25", "%int = OpTypeInt 32 1",
          "%p_f_int = OpTypePointer Function %int", "%p_f_float = OpTypePointer Function %float",
          "%cull_t = OpTypeStruct %bool" + (" %int" if block else ""),
          "%a_v4 = OpTypeArray %v4float %c128", "%a_v3u = OpTypeArray %v3uint %c128", "%a_cull = OpTypeArray %cull_t %c128",
          "%p_in_uint = OpTypePointer Input %uint", "%p_in_v3 = OpTypePointer Input %v3uint",
          "%p_wg_uint = OpTypePointer Workgroup %uint", "%p_out_a4 = OpTypePointer Output %a_v4",
          "%p_out_v4 = OpTypePointer Output %v4float", "%p_out_a3 = OpTypePointer Output %a_v3u",
          "%p_out_v3 = OpTypePointer Output %v3uint", "%p_out_ac = OpTypePointer Output %a_cull",
          "%p_out_b = OpTypePointer Output %bool", "%p_f_v4 = OpTypePointer Function %v4float",
          "%p_f_uint = OpTypePointer Function %uint", "%p_f_bool = OpTypePointer Function %bool",
          "%wgid = OpVariable %p_in_v3 Input", "%local_index = OpVariable %p_in_uint Input",
          "%ms_counts = OpVariable %p_wg_uint Workgroup",
          "%ms_prim_idx = OpVariable %p_out_a3 Output", "%ms_cull = OpVariable %p_out_ac Output"]
    a += ["%a_clip = OpTypeArray %float %c1", "%vtx_t = OpTypeStruct %v4float %a_clip", "%a_vtx = OpTypeArray %vtx_t %c128",
          "%p_out_vtx = OpTypePointer Output %a_vtx", "%p_out_f = OpTypePointer Output %float",
          "%p_out_int = OpTypePointer Output %int", "%p_f_clip = OpTypePointer Function %a_clip",
          "%ms_out_vtx = OpVariable %p_out_vtx Output"] if block else ["%ms_out_pos = OpVariable %p_out_a4 Output"]
    a += ["%%ms_out_param%d = OpVariable %%p_out_a4 Output" % i for i in P]
    a += ["%main = OpFunction %void None %fn", "%entry = OpLabel", "%ms_pos = OpVariable %p_f_v4 Function",
          "%ms_prim = OpVariable %p_f_uint Function", "%ms_has_vtx = OpVariable %p_f_bool Function",
          "%ms_has_prim = OpVariable %p_f_bool Function"]
    a += ["%ms_clip = OpVariable %p_f_clip Function", "%ms_layer = OpVariable %p_f_int Function"] if block else []
    a += ["%%ms_param%d = OpVariable %%p_f_v4 Function" % i for i in P]
    a += ["%lane = OpLoad %uint %local_index", "%g3 = OpLoad %v3uint %wgid", "%g = OpCompositeExtract %uint %g3 0",
          "%col = OpShiftRightLogical %uint %lane %c1", "%odd = OpBitwiseAnd %uint %lane %c1", "%row = OpIAdd %uint %g %odd",
          "%fc = OpConvertUToF %float %col", "%fr = OpConvertUToF %float %row", "%x0 = OpFMul %float %fc %f_x",
          "%y0 = OpFMul %float %fr %f_y", "%x = OpFSub %float %x0 %f1", "%y = OpFSub %float %y0 %f1",
          "%pos = OpCompositeConstruct %v4float %x %y %f0 %f1", "OpStore %ms_pos %pos",
          "%uv = OpCompositeConstruct %v4float %x0 %y0 %f0 %f1"]
    for i in P:
        a += ["%%pv%d = OpVectorTimesScalar %%v4float %%uv %%f%d" % (i, i + 1), "OpStore %%ms_param%d %%pv%d" % (i, i)]
    a += ["%cd = OpAccessChain %p_f_float %ms_clip %c0", "OpStore %cd %x", "%lay = OpBitcast %int %odd",
          "OpStore %ms_layer %lay"] if block else []
    a += ["%n1 = OpIAdd %uint %lane %c1", "%n2 = OpIAdd %uint %lane %c2", "%s1 = OpShiftLeftLogical %uint %n1 %c10",
          "%s2 = OpShiftLeftLogical %uint %n2 %c20", "%o1 = OpBitwiseOr %uint %lane %s1", "%o2 = OpBitwiseOr %uint %o1 %s2",
          "OpStore %ms_prim %o2", "OpStore %ms_has_vtx %true", "OpStore %ms_has_prim %true",
          "%first = OpIEqual %bool %lane %c0", "OpSelectionMerge %counted None", "OpBranchConditional %first %count %counted",
          "%count = OpLabel", "OpStore %%ms_counts %%c%d" % (128 | 126 << 12), "OpBranch %counted", "%counted = OpLabel",
          "OpControlBarrier %c2 %c2 %c264", "%msc = OpLoad %uint %ms_counts", "%msv0 = OpBitwiseAnd %uint %msc %c4095",
          "%msp1 = OpShiftRightLogical %uint %msc %c12", "%msp0 = OpBitwiseAnd %uint %msp1 %c4095",
          "%msv = OpExtInst %uint %glsl UMin %msv0 %c128", "%msp = OpExtInst %uint %glsl UMin %msp0 %c128",
          "OpSetMeshOutputsEXT %msv %msp", "%mli = OpLoad %uint %local_index", "%mhv = OpLoad %bool %ms_has_vtx",
          "%mvi = OpULessThan %bool %mli %msv", "%mwv = OpLogicalAnd %bool %mhv %mvi", "OpSelectionMerge %ms_vend None",
          "OpBranchConditional %mwv %ms_vdo %ms_vend", "%ms_vdo = OpLabel", "%mpv = OpLoad %v4float %ms_pos",
          "%mpp = OpAccessChain %p_out_v4 " + ("%ms_out_vtx %mli %c0" if block else "%ms_out_pos %mli"), "OpStore %mpp %mpv"]
    a += ["%mcs = OpAccessChain %p_f_float %ms_clip %c0", "%mcv = OpLoad %float %mcs",
          "%mcvp = OpAccessChain %p_out_f %ms_out_vtx %mli %c1 %c0", "OpStore %mcvp %mcv"] if block else []
    for i in P:
        a += ["%%mq%d = OpLoad %%v4float %%ms_param%d" % (i, i), "%%mqp%d = OpAccessChain %%p_out_v4 %%ms_out_param%d %%mli" % (i, i),
              "OpStore %%mqp%d %%mq%d" % (i, i)]
    a += ["OpBranch %ms_vend", "%ms_vend = OpLabel", "%mhp = OpLoad %bool %ms_has_prim", "%mpi = OpULessThan %bool %mli %msp",
          "%mwp = OpLogicalAnd %bool %mhp %mpi", "OpSelectionMerge %ms_pend None", "OpBranchConditional %mwp %ms_pdo %ms_pend",
          "%ms_pdo = OpLabel", "%mpr = OpLoad %uint %ms_prim", "%mi0 = OpBitwiseAnd %uint %mpr %c511",
          "%mr1 = OpShiftRightLogical %uint %mpr %c10", "%mi1 = OpBitwiseAnd %uint %mr1 %c511",
          "%mr2 = OpShiftRightLogical %uint %mpr %c20", "%mi2 = OpBitwiseAnd %uint %mr2 %c511",
          "%mix = OpCompositeConstruct %v3uint %mi0 %mi1 %mi2", "%mixp = OpAccessChain %p_out_v3 %ms_prim_idx %mli",
          "OpStore %mixp %mix", "%mnb = OpShiftRightLogical %uint %mpr %c31", "%mnull = OpINotEqual %bool %mnb %c0",
          "%mcp = OpAccessChain %p_out_b %ms_cull %mli %c0", "OpSelectionMerge %ms_cend None",
          "OpBranchConditional %mnull %ms_cull1 %ms_cull0", "%ms_cull1 = OpLabel", "OpStore %mcp %true", "OpBranch %ms_cend",
          "%ms_cull0 = OpLabel", "OpStore %mcp %false", "OpBranch %ms_cend", "%ms_cend = OpLabel"]
    a += ["%mlyv = OpLoad %int %ms_layer", "%mlyp = OpAccessChain %p_out_int %ms_cull %mli %c1", "OpStore %mlyp %mlyv"] if block \
        else []
    a += ["OpBranch %ms_pend", "%ms_pend = OpLabel", "OpReturn", "OpFunctionEnd"]
    return "\n".join(a) + "\n"


def ps_inputs(params, used):
    decl = "".join("layout(location = %d) in vec4 i_%d;\n" % (i, i) for i in range(params))
    return HEAD + decl + "layout(location = 0) out vec4 o_color;\nvoid main() { o_color = %s; }\n" % \
        " + ".join("i_%d" % i for i in range(used))


# name: (glslang stage or "asm", text, stage in index.json)
SHADERS = {
    "synth_vs": ("vert", VS, "vs"),
    "synth_ps_texture": ("frag", PS_TEXTURE, "ps"),
    "synth_ps_two": ("frag", PS_TWO, "ps"),
    "synth_ps_ids": ("frag", PS_IDS, "ps"),
    "synth_cs": ("comp", CS, "cs"),
    "synth_ms_small": ("asm", mesh(2), "ms"),    # fits as it is
    "synth_ps_small": ("frag", ps_inputs(2, 2), "ps"),
    "synth_ms_full": ("asm", mesh(15), "ms"),    # 16 float4 a vertex: at Metal's mesh size, over its threadgroup memory
    "synth_ps_full": ("frag", ps_inputs(15, 15), "ps"),
    "synth_ms_dead": ("asm", mesh(24), "ms"),    # over the mesh size until the outputs no pixel shader reads are gone
    "synth_ps_dead": ("frag", ps_inputs(24, 4), "ps"),
    "synth_ms_wide": ("asm", mesh(24), "ms"),    # over it with every output read
    "synth_ms_block": ("asm", mesh(26, block=True), "ms"),    # the same with a clip distance and a layer
    "synth_ps_block": ("frag", ps_inputs(26, 26), "ps"),
    "synth_ps_wide": ("frag", ps_inputs(24, 24), "ps"),
}


def dxbc_with_targets(types):
    """A DXBC container with only an OSG1 signature: SV_Target registers 0.. of the given types."""
    code = {"uint": 1, "int": 2, "float": 3}
    names = 8 + 32 * len(types)
    entries = b"".join(struct.pack("<8I", 0, names, i, 64, code[t], i, 0x0F, 0) for i, t in enumerate(types))
    sig = struct.pack("<2I", len(types), 8) + entries + b"SV_Target\0"
    part = b"OSG1" + struct.pack("<I", len(sig)) + sig
    return b"DXBC" + b"\0" * 16 + struct.pack("<3I", 1, 36 + len(part), 1) + struct.pack("<I", 36) + part


def write(shaders_dir, names=None):
    spirv, dxbc = os.path.join(shaders_dir, "spirv"), os.path.join(shaders_dir, "dxbc")
    os.makedirs(spirv, exist_ok=True)
    os.makedirs(dxbc, exist_ok=True)
    index = {}
    for name, (stage, text, kind) in SHADERS.items():
        if names is not None and name not in names:
            continue
        src, out = os.path.join(spirv, "%s.%s" % (name, stage)), os.path.join(spirv, name + ".spv")
        with open(src, "w") as f:
            f.write(text)
        cmd = [SPIRV_AS, "--target-env", "spv1.5", src, "-o", out] if stage == "asm" else \
            [GLSLANG, "-V", "-g0", "--target-env", "vulkan1.2", "-S", stage, src, "-o", out]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            raise SystemExit("%s refuses %s:\n%s" % (cmd[0], name, r.stdout + r.stderr))
        os.remove(src)
        index[name] = {"stage": kind, "spv": name + ".spv"}
        if kind == "ms":
            index[name].update(max_vertices=128, max_primitives=128)
    with open(os.path.join(dxbc, "synth_ps_ids.dxbc"), "wb") as f:
        f.write(dxbc_with_targets(["float", "uint"]))
    with open(os.path.join(spirv, "index.json"), "w") as f:
        json.dump(index, f, indent=1)
    return {n: v["stage"] for n, v in index.items()}


# The end a wave64 mesh shader takes: hand-written console programs (wave64/*.s, disassembled as the game's are) through the real
# translators. "count" has fewer threads than a wave, which the form with two console lanes a thread refuses; "many" is over Metal's
# mesh size. name: (vertices and primitives, threads)
WAVE64 = {"wave64_ms_leaf": (64, 64), "wave64_ms_count": (48, 48), "wave64_ms_many": (126, 128)}


def mesh_container(size, threads):
    """A DXBC container with only the PSV0 part of a triangle mesh shader."""
    info = bytearray(52)
    struct.pack_into("<IIIHHII", info, 0, 0, 0, 0, size, size, 0, 0xFFFFFFFF)
    info[24], info[27] = 13, 2
    struct.pack_into("<3I", info, 36, threads, 1, 1)
    psv = struct.pack("<I", len(info)) + bytes(info)
    part = b"PSV0" + struct.pack("<I", len(psv)) + psv
    return b"DXBC" + b"\0" * 16 + struct.pack("<3I", 1, 36 + len(part), 1) + struct.pack("<I", 36) + part


def write_wave64(shaders_dir):
    """Adds the WAVE64 shaders to a corpus write() made: their listings and containers, and their base modules."""
    spirv, dxbc = os.path.join(shaders_dir, "spirv"), os.path.join(shaders_dir, "dxbc")
    disasm = os.path.join(dxbc, "disasm")
    os.makedirs(disasm, exist_ok=True)
    for name, (size, threads) in WAVE64.items():
        shutil.copy(os.path.join(HERE, "wave64", name + ".s"), disasm)
        with open(os.path.join(dxbc, name + ".dxbc"), "wb") as f:
            f.write(mesh_container(size, threads))
    with open(os.path.join(dxbc, "index.json"), "w") as f:
        json.dump([{"file": n + ".dxbc", "stage": "ms"} for n in WAVE64], f)
    base = os.path.join(shaders_dir, "wave64")
    r = subprocess.run([sys.executable, "-I", "-B", os.path.join(ROOT, "shaders_vk", "translator", "tools", "rdna2spirv.py"), disasm,
                        "--out", base, "--no-asm", "--wave64-emulate", "--f16-interp-fallback"], capture_output=True, text=True)
    with open(os.path.join(base, "index.json")) as f:
        new = json.load(f)
    if r.returncode or set(new) != set(WAVE64):
        raise SystemExit("the translator refuses a synthetic program:\n" + r.stdout + r.stderr)
    with open(os.path.join(spirv, "index.json")) as f:
        index = json.load(f)
    for name in new:
        os.replace(os.path.join(base, name + ".spv"), os.path.join(spirv, name + ".spv"))
    with open(os.path.join(spirv, "index.json"), "w") as f:
        json.dump(dict(index, **new), f, indent=1)


def pairs():
    draws = [{"ms": "synth_ms_" + s, "ps": "synth_ps_" + s} for s in ("small", "full", "dead", "wide", "block")]
    draws += [{"ms": n, "ps": "synth_ps_wide" if n.endswith("many") else "synth_ps_small"} for n in WAVE64]
    return {"graphics": [{"vs": "synth_vs", "ps": "synth_ps_texture"}, {"vs": "synth_vs", "ps": "synth_ps_ids"}] + draws,
            "compute": [{"cs": "synth_cs"}], "digest_aliases": {}}
