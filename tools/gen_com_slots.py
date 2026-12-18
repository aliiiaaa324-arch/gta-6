#!/usr/bin/env python3
"""Generate the COM slot tables of include/gta6rt/com_proxy.hpp from MIDL-style C++ interface headers.

    python3 -I -B tools/gen_com_slots.py --out include/gta6rt/com_tables_d3d12.hpp --guard D3D12 \
        --header third_party/DirectX-Headers/include/directx/d3d12.h
    python3 -I -B tools/gen_com_slots.py --out include/gta6rt/com_tables_dxgi.hpp --guard DXGI \
        --header d3d12_vulkan/include/dxgi.h ... (the files that hold the interfaces; includes are followed)

For every `MIDL_INTERFACE("guid") IName : public IParent { virtual RET STDMETHODCALLTYPE M(params) = 0; ... }` the output
specializes gta6rt::com::InterfaceTraits<IName> with the IID and the vtable slots in declaration order (parent first).
Where the header has `#if defined(_MSC_VER) || !defined(_WIN32) <natural struct return> #else <RetVal form> #endif`
the RetVal branch is taken: it is what the Win64 vtable really has (hidden result pointer right after `this`) and what
the host's d3d12 layer is compiled against (d3d12_vulkan/tools/patch_d3d12_retval.py).

--check lists, per interface, the methods whose parameters need more than the default translation (arrays of interface
pointers, structs that embed interface pointers); those are the ones com_d3d12_structs.hpp has translators for.
"""
import argparse
import os
import re
import sys

COND = re.compile(r"#if defined\(_MSC_VER\) \|\| !defined\(_WIN32\)\n(.*?)\n#else\n(.*?)\n#endif", re.S)
IFACE = re.compile(r'MIDL_INTERFACE\("([0-9a-fA-F-]{36})"\)\s*(\w+)\s*:\s*public\s+(\w+)\s*\{(.*?)\n\s*\};', re.S)
SAL_HEAD = re.compile(r"\b_[A-Za-z0-9_]+_\b")

# Structs that carry interface pointers (the guest's proxy would reach the host unchanged otherwise).
EMBEDS_COM = {
    "D3D12_RESOURCE_BARRIER", "D3D12_TEXTURE_COPY_LOCATION", "D3D12_GRAPHICS_PIPELINE_STATE_DESC",
    "D3D12_COMPUTE_PIPELINE_STATE_DESC", "D3D12_PIPELINE_STATE_STREAM_DESC", "D3D12_BARRIER_GROUP",
    "D3D12_STATE_OBJECT_DESC", "D3D12_RENDER_PASS_RENDER_TARGET_DESC",
}

# Structs include/gta6rt/com_d3d12_structs.hpp translates (argument codecs exist). Everything else in EMBEDS_COM gets a
# stub slot: logged on first call, E_NOTIMPL back to the guest.
TRANSLATED = {
    "D3D12_RESOURCE_BARRIER", "D3D12_TEXTURE_COPY_LOCATION", "D3D12_GRAPHICS_PIPELINE_STATE_DESC",
    "D3D12_COMPUTE_PIPELINE_STATE_DESC", "D3D12_PIPELINE_STATE_STREAM_DESC", "D3D12_BARRIER_GROUP",
}


def strip_sal(s):
    """Remove SAL annotations, including their parenthesised arguments (which may nest)."""
    out, i = [], 0
    while i < len(s):
        m = SAL_HEAD.match(s, i) if (i == 0 or not (s[i - 1].isalnum() or s[i - 1] == "_")) else None
        if not m:
            out.append(s[i])
            i += 1
            continue
        i = m.end()
        j = i
        while j < len(s) and s[j] in " \t\n":
            j += 1
        if j < len(s) and s[j] == "(":
            depth = 0
            while j < len(s):
                if s[j] == "(":
                    depth += 1
                elif s[j] == ")":
                    depth -= 1
                    if depth == 0:
                        j += 1
                        break
                j += 1
            i = j
    return "".join(out)


def split_params(s):
    out, depth, cur = [], 0, []
    for ch in s:
        if ch in "(<[":
            depth += 1
        elif ch in ")>]":
            depth -= 1
        if ch == "," and depth == 0:
            out.append("".join(cur))
            cur = []
        else:
            cur.append(ch)
    if "".join(cur).strip():
        out.append("".join(cur))
    return out


def param_type(p):
    """`const D3D12_X *pDesc` -> `const D3D12_X*`; arrays decay; the parameter name is dropped."""
    p = " ".join(strip_sal(p).split())
    arrays = len(re.findall(r"\[[^\]]*\]", p))
    p = re.sub(r"\s*\[[^\]]*\]", "", p)   # `const FLOAT c[4]` decays to a pointer: drop the extent, add `*` below
    p = p.replace("&", " & ")
    p = re.sub(r"\s*\*\s*", "* ", p).strip()
    m = re.match(r"^(.*?[\s*&])(\w+)$", p)
    if m and m.group(1).strip():
        # the last identifier is a name unless it is the only token of a bare type (`UINT`) or a qualifier
        if m.group(2) not in ("const", "volatile"):
            p = m.group(1).strip()
    p = re.sub(r"\s+", " ", p).replace("* *", "**").replace("* const", "* const").strip()
    return p + "*" * arrays


def parse_methods(body, take_retval=True):
    body = re.sub(r"//[^\n]*", "", body)
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    body = COND.sub(lambda m: m.group(2) if take_retval else m.group(1), body)
    methods = []
    for stmt in body.split(";"):
        stmt = " ".join(stmt.split())
        if "virtual" not in stmt or "= 0" not in stmt:
            continue
        m = re.match(r"^(?:public:)?\s*virtual\s+(.*?)\s*STDMETHODCALLTYPE\s+(\w+)\s*\((.*)\)\s*(const)?\s*=\s*0$", stmt)
        if not m:
            raise SystemExit("cannot parse method: " + stmt)
        ret, name, params, const = m.groups()
        ret = " ".join(strip_sal(ret).split()).replace(" *", "*")
        ptypes = [param_type(p) for p in split_params(params)]
        if ptypes == ["void"]:
            ptypes = []
        methods.append((ret, name, ptypes, bool(const)))
    return methods


COUNT_TYPES = re.compile(r"^(const )?(UINT|UINT32|UINT64|ULONG|DWORD|INT|int|unsigned|SIZE_T|size_t)$")


def needs_stub(ptypes):
    for i, t in enumerate(ptypes):
        base = re.sub(r"\bconst\b", "", t).replace("*", "").strip()
        if base in EMBEDS_COM and base not in TRANSLATED:
            return True
        # `I* const*`: the codec reads the element count from the parameter just before it
        if re.match(r"^\w+\* const\*$", t) and not (i > 0 and COUNT_TYPES.match(ptypes[i - 1])):
            return True
    return False


def flags_for(ptypes):
    """Why a method needs more than the default argument translation (empty = nothing special)."""
    why = []
    for t in ptypes:
        base = re.sub(r"\bconst\b", "", t).replace("*", "").strip()
        if re.search(r"\bI\w+\*\s*const\s*\*", t) or re.search(r"\bI\w+\s*\*\s*const\s*\*", t):
            why.append("array of interface pointers: " + t)
        if base in EMBEDS_COM:
            why.append("struct with interface pointers: " + t)
    return why


def read_with_includes(path, seen, root):
    if path in seen or not os.path.exists(path):
        return ""
    seen.add(path)
    text = open(path, encoding="utf-8", errors="replace").read()
    out = [text]
    for inc in re.findall(r'#include\s+"([^"]+)"', text):
        out.append(read_with_includes(os.path.join(os.path.dirname(path), inc), seen, root))
    return "\n".join(out)


def guid_args(guid):
    a, b, c, d, e = guid.split("-")
    tail = d + e
    return "0x%s, 0x%s, 0x%s, %s" % (a.lower(), b.lower(), c.lower(), ", ".join("0x" + tail[i:i + 2].lower() for i in range(0, 16, 2)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--header", action="append", required=True)
    ap.add_argument("--out")
    ap.add_argument("--guard", required=True)
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--skip", action="append", default=[], help="interface names to leave out")
    ap.add_argument("--define", action="append", default=[], help="extra include of the output (e.g. <d3d12.h>)")
    args = ap.parse_args()

    seen = set()
    text = "\n".join(read_with_includes(h, seen, os.getcwd()) for h in args.header)
    ifaces = {}
    order = []
    for guid, name, parent, body in IFACE.findall(text):
        if name in ifaces or name in args.skip:
            continue
        ifaces[name] = (guid, parent, parse_methods(body))
        order.append(name)

    total = sum(len(v[2]) for v in ifaces.values())
    flagged = []
    for name in order:
        for ret, m, pt, _ in ifaces[name][2]:
            why = flags_for(pt)
            if why:
                flagged.append((name, m, why))
    if args.check or not args.out:
        print("%d interfaces, %d methods, %d need a struct/array translator" % (len(ifaces), total, len(flagged)))
        for name, m, why in flagged:
            print("  %s::%s  <- %s" % (name, m, "; ".join(why)))
        if not args.out:
            return 0

    # parents must be defined before children; an unknown parent (IUnknown, or an interface of another table) is fine
    done, sorted_names = set(), []

    def visit(n):
        if n in done or n not in ifaces:
            return
        done.add(n)
        visit(ifaces[n][1])
        sorted_names.append(n)

    for n in order:
        visit(n)

    o = []
    o.append("// GENERATED by tools/gen_com_slots.py from the %s headers: do not edit." % args.guard)
    o.append("// %d interfaces, %d methods. Regenerate with the command in the script's header." % (len(ifaces), total))
    o.append("#pragma once")
    o.append("#ifndef GTA6RT_COM_TABLES_%s_HPP" % args.guard)
    o.append("#define GTA6RT_COM_TABLES_%s_HPP" % args.guard)
    o.append("")
    o.append("#include <gta6rt/com_proxy.hpp>")
    for d in args.define:
        o.append("#include %s" % d)
    o.append("")
    o.append("namespace gta6rt::com {")
    for name in sorted_names:
        guid, parent, methods = ifaces[name]
        o.append("")
        o.append("template <>")
        o.append("struct InterfaceTraits<%s> {" % name)
        o.append("    static constexpr Guid iid = make_guid(%s);" % guid_args(guid))
        o.append('    static constexpr const char* name = "%s";' % name)
        o.append("    template <class Leaf>")
        o.append("    static void slots(SlotList& out) {")
        o.append("        InterfaceTraits<%s>::template slots<Leaf>(out);" % ("::IUnknown" if parent == "IUnknown" else parent))
        for ret, m, pt, const in methods:
            sig = "%s (%s::*)(%s)%s" % (ret, name, ", ".join(pt), " const" if const else "")
            macro = "GTA6RT_COM_SLOT_STUB(out, Leaf, %s, %s, %s);" % (name, m, sig) if needs_stub(pt) else \
                "GTA6RT_COM_SLOT(out, Leaf, %s, %s, %s);" % (name, m, sig)
            o.append("        " + macro)
        o.append("    }")
        o.append("};")
    o.append("")
    o.append("// Registers every interface of this table with the proxy layer (IID lookup for REFIID + void** out-parameters).")
    o.append("inline void register_%s_interfaces() {" % args.guard.lower())
    for name in sorted_names:
        o.append("    register_interface<%s>();" % name)
    o.append("}")
    o.append("")
    o.append("}  // namespace gta6rt::com")
    o.append("")
    o.append("#endif")
    with open(args.out, "w") as f:
        f.write("\n".join(o) + "\n")
    print("wrote %s: %d interfaces, %d methods, %d flagged" % (args.out, len(ifaces), total, len(flagged)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
