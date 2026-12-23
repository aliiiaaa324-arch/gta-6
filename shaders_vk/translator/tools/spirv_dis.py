"""Pure-Python SPIR-V disassembler (standard library only), the other direction of tools/spirv_asm.py with its tables.

Writes what `spirv-dis --raw-id --no-header` writes for the modules the translator and the Metal recipe make, so that a pass that
works on that text (shaderc_msl/tools/mesh_split.py) runs where no SPIRV-Tools are, as on a phone.

As a module:
    from spirv_dis import disassemble
    text = disassemble(words)
"""
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from spirv_asm_tables import (  # noqa: E402
    BIT_ENUMS, GLSL_STD_450, INSTRUCTIONS, NONSEMANTIC_DEBUGPRINTF, NONSEMANTIC_SHADER_DEBUGINFO_100, VALUE_ENUMS,
)

SPIRV_MAGIC = 0x07230203
INDENT = 15
_IDS = frozenset(("IdRef", "IdScope", "IdMemorySemantics"))
_EXT_SETS = {"GLSL.std.450": GLSL_STD_450, "NonSemantic.DebugPrintf": NONSEMANTIC_DEBUGPRINTF,
             "NonSemantic.Shader.DebugInfo.100": NONSEMANTIC_SHADER_DEBUGINFO_100}
_VENDORS = ("KHR", "EXT", "GOOGLE", "NV", "AMD", "INTEL", "ALTERA", "AMDX", "NVX", "HUAWEI", "QCOM", "ARM")
_FLOATS = {16: (5, 10), 32: (8, 23), 64: (11, 52)}  # exponent and fraction bits


class SpirvDisError(ValueError):
    """The words are no module these tables can name."""


def _rank(name):
    """Of two names of one value the module text has the core one, else the one of the most general vendor."""
    for i, v in enumerate(_VENDORS):
        if name.endswith(v):
            return i + 1
    return 0


def _by_value(table, value):
    out = {}
    for name, entry in table.items():
        v = value(entry)
        if v not in out or _rank(name) < _rank(out[v][0]):
            out[v] = (name, entry)
    return out


_OPS = {op: (name, e[1], e[2], e[3], all(k in _IDS and q in ("", "*") for k, q in e[3]) and name not in ("OpExtInst", "OpSwitch"))
        for op, (name, e) in _by_value(INSTRUCTIONS, lambda e: e[0]).items()}
_VALUES = {kind: {v: (n, e[1]) for v, (n, e) in _by_value(t, lambda e: e[0]).items()} for kind, t in VALUE_ENUMS.items()}
_BITS = {kind: sorted((v, n, e[1]) for v, (n, e) in _by_value(t, lambda e: e[0]).items() if v) for kind, t in BIT_ENUMS.items()}
_ZERO = {kind: next((n for n, e in sorted(t.items(), key=lambda x: _rank(x[0])) if e[0] == 0), "None") for kind, t in BIT_ENUMS.items()}


def _hex_float(bits, width):
    """SPIRV-Tools' spelling of an infinity, a NaN, a subnormal number, and of every 16-bit float."""
    exponent_bits, fraction_bits = _FLOATS[width]
    sign = "-" if bits >> (width - 1) & 1 else ""
    exponent = bits >> fraction_bits & (1 << exponent_bits) - 1
    fraction = bits & (1 << fraction_bits) - 1
    bias = (1 << exponent_bits - 1) - 1
    if not exponent and not fraction:
        return sign + "0x0p+0"
    power = exponent - bias
    if not exponent:
        shift = fraction_bits + 1 - fraction.bit_length()
        fraction = fraction << shift & (1 << fraction_bits) - 1
        power = 1 - bias - shift
    digits = -(-fraction_bits // 4)
    text = ("%0*x" % (digits, fraction << 4 * digits - fraction_bits)).rstrip("0")
    return "%s0x1%sp%+d" % (sign, "." + text if text else "", power)


def _number(kind, words):
    """A constant of the type `kind` = ("int", width, signed) or ("float", width)."""
    width = kind[1]
    value = words[0] | words[1] << 32 if len(words) > 1 else words[0]
    if kind[0] == "int":
        if kind[2]:
            bits = max(width, 32)
            value &= (1 << bits) - 1
            value -= value >> bits - 1 << bits
        else:
            value &= (1 << width) - 1
        return str(value)
    if width not in _FLOATS:
        raise SpirvDisError("a float of %d bits" % width)
    value &= (1 << width) - 1
    exponent_bits, fraction_bits = _FLOATS[width]
    exponent = value >> fraction_bits & (1 << exponent_bits) - 1
    if width == 16 or exponent == (1 << exponent_bits) - 1 or (exponent == 0 and value & (1 << fraction_bits) - 1):
        return _hex_float(value, width)
    if width == 32:
        return "%.9g" % struct.unpack("<f", struct.pack("<I", value))[0]
    return "%.17g" % struct.unpack("<d", struct.pack("<Q", value))[0]


def _string(words, at, end):
    """(the literal, the word after it)"""
    raw = b""
    while at < end:
        raw += struct.pack("<I", words[at])
        at += 1
        if b"\0" in raw[-4:]:
            return raw[:raw.index(b"\0")].decode("utf-8", "surrogateescape"), at
    raise SpirvDisError("an unterminated string")


def disassemble(words):
    """The text of the module `words` (a sequence of 32-bit numbers)."""
    if len(words) < 5 or words[0] != SPIRV_MAGIC:
        raise SpirvDisError("not a SPIR-V module")
    out = []
    types, type_of, sets = {}, {}, {}  # number types, the type of each result, imported instruction sets
    at, end = 5, len(words)
    pad = " " * INDENT

    def operands(kinds, i, stop, text, opcode_context):
        for kind, how in kinds:
            while i < stop or not how:
                if i >= stop:
                    raise SpirvDisError("a cut instruction")
                i = operand(kind, i, stop, text, opcode_context)
                if how != "*":
                    break
        return i

    def operand(kind, i, stop, text, context):
        w = words[i]
        if kind in _IDS:
            text.append("%%%d" % w)
        elif kind == "LiteralString":
            s, i = _string(words, i, stop)
            text.append('"%s"' % s.replace("\\", "\\\\").replace('"', '\\"'))
            return i
        elif kind == "LiteralContextDependentNumber":
            t = types.get(context)
            if t is None:
                raise SpirvDisError("a constant of an unknown type")
            n = 2 if t[1] > 32 else 1
            text.append(_number(t, words[i:i + n]))
            return i + n
        elif kind == "PairLiteralIntegerIdRef":  # OpSwitch: numbers of the selector's type
            t = types.get(context, ("int", 32, 0))
            n = 2 if t[1] > 32 else 1
            text.append(_number(t, words[i:i + n]))
            text.append("%%%d" % words[i + n])
            return i + n + 1
        elif kind == "PairIdRefIdRef":
            text += ["%%%d" % w, "%%%d" % words[i + 1]]
            return i + 2
        elif kind == "PairIdRefLiteralInteger":
            text += ["%%%d" % w, str(words[i + 1])]
            return i + 2
        elif kind == "LiteralSpecConstantOpInteger":
            name, _, _, kinds, _ = _OPS[w]
            text.append(name[2:])
            return operands(kinds, i + 1, stop, text, context)
        elif kind == "LiteralExtInstInteger":
            entry = sets.get(words[i - 1], {}).get(w)
            text.append(entry or str(w))
        elif kind in _VALUES:
            name, parameters = _VALUES[kind].get(w, (str(w), ()))
            text.append(name)
            return operands(tuple((k, "") if isinstance(k, str) else k for k in parameters), i + 1, stop, text, context)
        elif kind in _BITS:
            names, more, left = [], [], w
            for value, name, parameters in _BITS[kind]:
                if value & left == value:
                    names.append(name)
                    more.append(parameters)
                    left &= ~value
            if left:
                raise SpirvDisError("unknown bits 0x%x of %s" % (left, kind))
            text.append("|".join(names) if names else _ZERO[kind])
            i += 1
            for parameters in more:
                i = operands(tuple((k, "") if isinstance(k, str) else k for k in parameters), i, stop, text, context)
            return i
        else:
            text.append(str(w))
        return i + 1

    while at < end:
        first = words[at]
        opcode, count = first & 0xFFFF, first >> 16
        stop = at + count
        if not count or stop > end or opcode not in _OPS:
            raise SpirvDisError("instruction %d of %d words at word %d" % (opcode, count, at))
        name, has_type, has_result, kinds, only_ids = _OPS[opcode]
        i, result_type, result = at + 1, 0, 0
        if has_type:
            result_type = words[i]
            i += 1
        if has_result:
            result = words[i]
            i += 1
            if has_type:
                type_of[result] = result_type
        text = [name]
        if has_type:
            text.append("%%%d" % result_type)
        if only_ids:
            text += ["%%%d" % w for w in words[i:stop]]
        else:
            i = operands(kinds, i, stop, text, type_of.get(words[i]) if name == "OpSwitch" else result_type)
            if i != stop:
                raise SpirvDisError("%s with %d words too many" % (name, stop - i))
        if name == "OpTypeInt":
            types[result] = ("int", words[at + 2], words[at + 3])
        elif name == "OpTypeFloat":
            types[result] = ("float", words[at + 2])
        elif name == "OpExtInstImport":
            table = _EXT_SETS.get(_string(words, at + 2, stop)[0], {})
            sets[result] = {v: n for v, (n, _) in _by_value(table, lambda v: v).items()}
        if has_result:
            digits = str(result)
            out.append(" " * (INDENT - 4 - len(digits)) + "%" + digits + " = " + " ".join(text))
        else:
            out.append(pad + " ".join(text))
        at = stop
    out.append("")
    return "\n".join(out)
