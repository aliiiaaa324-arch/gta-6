#!/usr/bin/env python3
"""The fastest measured form of a text store's shaders (shaderc_msl.finish_text): the store recipe's MSL with the passes that
paid on the Mac (STATUS.md, "mesh-speed worker"; d3d12_metal/STATUS.md, "two console lanes a thread"). Each pass is exact.

  pixel, vertex             one_lookup, short_lookup, fp_inline, hash_memo
  mesh, two lanes a thread  the same; its staged outputs stay in threadgroup memory while they fit Metal's limits
  mesh, one lane a thread   its staged outputs in thread variables, the exchange rounds' passes, then the same
  compute                   one_lookup, short_lookup, fp_inline (hash_memo costs a loop more than it saves there)

A pass that does not know a text's shape leaves it alone and the others still run."""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(1, os.path.join(HERE, "..", "..", "d3d12_metal", "tools"))
import mesh_out_private  # noqa: E402
import mesh_tg_pack  # noqa: E402
import mspeed_passes  # noqa: E402
import one_lookup  # noqa: E402
import w64p_msl  # noqa: E402

ROUNDS = ("chain_segments", "round_counts_simd", "barrier_tg_only", "simd_votes")
SHADING = ("one_lookup", "short_lookup", "fp_inline", "hash_memo")
COMPUTE = ("one_lookup", "short_lookup", "fp_inline")
PASSES = {**mspeed_passes.PASSES, "one_lookup": one_lookup.one_lookup, "short_lookup": one_lookup.short_lookup}


def apply(text, names):
    """(text, the names of the passes that changed it)"""
    done = []
    for name in names:
        try:
            new, _ = PASSES[name](text)
        except (AttributeError, KeyError, ValueError):
            continue
        if new != text:
            text = new
            done.append(name)
    return text, done


def shading(text, entry="main0"):
    """A pixel or vertex text whose entry function is `entry`."""
    text, done = apply(text.replace(entry + "(", "main0("), SHADING)
    return text.replace("main0(", entry + "("), done


def compute(text):
    return apply(text, COMPUTE)


def fits(text):
    """Whether a mesh text is inside Metal's limits on threadgroup memory, alone and with the mesh size (19.75 bytes a primitive
    in it, STATUS.md "Total mesh size")."""
    size = mesh_tg_pack.tg_bytes(text)[0]
    return size is None or not mesh_tg_pack.over(size, mesh_tg_pack.mesh_bytes(text) + 20 * 128)


def packed(text):
    new, n = mesh_tg_pack.pack(text, mesh_tg_pack.tg_bytes(text)[1])
    return new, ["pack_threadgroup_vec3"] if n else []


def private_outputs(text, split, lane_map):
    """The staged outputs in thread variables: (text, pass names), the text as it was when one is used in another way."""
    try:
        if lane_map and split:
            new, name = w64p_msl.privatize_split(text, lane_map)[0], "private_mesh_outputs_split"
        elif lane_map:
            new, name = w64p_msl.privatize_pairs(w64p_msl.copy_loops_as_slots(text))[0], "private_mesh_outputs_pairs"
        else:
            new, name = mesh_out_private.privatize(text, split)[0], mesh_out_private.PASS
    except (KeyError, ValueError):
        new = None
    return (text, []) if new is None else (new, [name])


def mesh(text, split=False, lane_map=None):
    """(text, pass names) of a mesh shader; `lane_map`: true for a program with two console lanes a thread (for a split variant
    mesh_split_lanes.py's lane map)."""
    done = []
    if lane_map:
        if split and not fits(text):
            new, done = packed(text)
            text, done = (new, done) if fits(new) else (text, [])
        if not fits(text):
            text, done = private_outputs(text, split, lane_map)
    else:
        text, done = private_outputs(text, split, None)
    if not fits(text):
        text, more = packed(text)
        done += more
    text, more = apply(text, SHADING if lane_map else ROUNDS + SHADING)
    return text, done + more
