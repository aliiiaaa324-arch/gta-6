#!/usr/bin/env python3
"""one_lookup: a descriptor is looked up once for all its uses. short_lookup: and in fewer steps.

A shader names a texture or a sampler by the eight words of its descriptor; the translator turns every use into a call that hashes
the words and probes a table for them (rdna2spirv.py desc_lookup), some forty operations and ten loads each time. A console compiler
unrolls a filter or loops over it, so one descriptor is used many times by one thread. The answer depends on the words and on the
table alone, and no work changes the table while a shader can read it (hash_memo in mspeed_passes.py relies on the same). So here a
call whose words nothing in a loop changes moves in front of it, and one whose words an earlier call had, where that one has always
run before, takes its answer. For the second, a word is a literal, an input, or a variable that gets its value once; one that only
passes another on counts as that one. A register array that is only used by number counts as so many variables. A call with a word of
another kind, such as a read of memory, stays where it is.

short_lookup reads an entry's words together, and the first entry it tries, nearly always the right one, without a loop. The
translator's own loop asks for word after word, each behind the answer to the one before.

  one_lookup.py IN.metal OUT.metal      both; prints how many calls there were and how many are left
"""
import re
import sys

from mspeed import functions

NAME = re.compile(r"\b_\d+\b")
WORD = re.compile(r"[A-Za-z_]\w*")
PLAIN = re.compile(r"_\d+|m_\d+|_m\d+|gl_\w+|spvDescriptorSet\d+|uint|int|float|ulong|long|as_type|extract_bits|select|min|max|true|false|u|ul")
DECLARED = re.compile(r"^\s*(?:const )?(?!return\b|device\b|threadgroup\b)[A-Za-z_][\w:]*(?:<[^=;]*>)? (_\d+)(?: = (.*))?;$")
ASSIGNED = re.compile(r"^\s*(_\d+) = (.*);$")
CHANGED = re.compile(r"(?:^|[\s(,;])(_\d+)(?:\.\w+|\[[^\]]*\])* (?:[-+*/%&|^]|<<|>>)?= |(_\d+)(?:\.\w+|\[[^\]]*\])*(?:\+\+|--)|(?:\+\+|--|&)(_\d+)\b")
LOOP = re.compile(r"^(?:for|while|do)\b")
NO_PLACE = re.compile(r"^(?:\}|else\b|for\b|while\b|do\b|case\b|default\b)")   # nothing of ours can stand right in front of these


def _closing(s, i):
    d = 0
    for j in range(i, len(s)):
        d += (s[j] in "([{") - (s[j] in ")]}")
        if d == 0:
            return j
    raise ValueError("no closing bracket")


def _arguments(s):
    out, d, start = [], 0, 0
    for i, c in enumerate(s):
        d += (c in "([{") - (c in ")]}")
        if c == "," and d == 0:
            out.append(s[start:i].strip())
            start = i + 1
    return out + [s[start:].strip()]


class _Body:
    """The statements of one function, a line each as SPIRV-Cross writes them, and the blocks they are in."""

    def __init__(self, lines, inputs, by_reference):
        self.lines = lines
        self.parent, self.head, self.block_of = [-1], [0], []   # of a block: the one around it, the line of the statement it belongs to
        self.end = {0: len(lines)}
        self.values = {}                                        # name -> [(line, block, what it gets)]; None: something no one-time value is
        self.declared = {}
        now, before = 0, 0
        for i, line in enumerate(lines):
            s = line.strip()
            if s.startswith("}"):
                self.end[now] = i
                now = self.parent[now]
            self.block_of.append(now)
            if s == "{":
                self.parent.append(now)
                self.head.append(before)
                now = len(self.parent) - 1
                continue
            if s:
                before = i
            self._look(i, line, now, by_reference)
        for name, once in inputs.items():
            self.declared[name] = 0
            if once:
                self.values.setdefault(name, []).insert(0, (-1, 0, name))

    def _look(self, i, line, block, by_reference):
        d = DECLARED.match(line)
        if d:
            self.declared[d.group(1)] = block
            if d.group(2) is not None:
                self.values.setdefault(d.group(1), []).append((i, block, d.group(2)))
            line = line[d.end(1):]
        else:
            a = ASSIGNED.match(line)
            if a:
                if a.group(1) != a.group(2):
                    self.values.setdefault(a.group(1), []).append((i, block, a.group(2)))
                line = a.group(2)
        for c in CHANGED.finditer(line):
            self.values.setdefault(next(g for g in c.groups() if g), []).append((i, block, None))
        for f in by_reference:
            for call in re.finditer(r"\b%s\(" % f, line):
                for name in NAME.findall(line[call.end():_closing(line, call.end() - 1)]):
                    self.values.setdefault(name, []).append((i, block, None))

    def inside(self, block, outer):
        while block >= 0 and block != outer:
            block = self.parent[block]
        return block == outer

    def source(self, name):
        """(the variable `name` passes on, or itself; the line and the block it gets its value in), None: not a one-time value."""
        for _ in range(64):
            got = self.values.get(name, [])
            if len(got) != 1 or got[0][2] is None:
                return None
            line, block, value = got[0]
            other = value if NAME.fullmatch(value) else None
            if other == name or other is None or other not in self.declared or not self.inside(self.declared[name], self.declared[other]):
                return name, line, block
            before = self.source(other)
            if before is None or before[1] >= line or not self.inside(block, before[2]) or not self.inside(self.declared[name], before[2]):
                return name, line, block
            name = other
        return None

    def key(self, words, at):
        """(the words by their sources, whether each has one value wherever it is in reach) for a call in line `at`; None: it stays."""
        if NO_PLACE.match(self.lines[at].strip()):
            return None
        out, once = [], True
        for word in words:
            if any(not PLAIN.fullmatch(w) for w in WORD.findall(word)):
                return None
            for name in set(NAME.findall(word)):
                got = self.source(name)
                if got and got[0] in self.declared and got[1] < at and self.inside(self.block_of[at], got[2]):
                    word = re.sub(r"\b%s\b" % name, got[0], word)
                elif name in self.declared and self.inside(self.block_of[at], self.declared[name]):
                    once = False
                else:
                    return None
            out.append(word)
        return tuple(out), once

    def place(self, at, words):
        """The line in front of which a call in line `at` can stand: outside every loop that leaves its words alone."""
        names = {n for word in words for n in NAME.findall(word)}
        block = self.block_of[at]
        while self.parent[block] >= 0:
            head, end = self.head[block], self.end[block]
            block = self.parent[block]
            if any(head <= line <= end for n in names for line, _, _ in self.values.get(n, ())) or not all(self.inside(block, self.declared[n]) for n in names):
                break
            if LOOP.match(self.lines[head].strip()):
                at = head
        return at


def _registers(body, back):
    """The body with a name for each register of an array that is used by number only; `back` gets what each stands for."""
    for array in set(re.findall(r"\bspvUnsafeArray<uint, \d+>&? (_\d+)\b", body)):
        if len(re.findall(r"\b%s\b" % array, body)) == len(re.findall(r"\b%s\[\d+u\]" % array, body)) + 1:
            def named(m):
                name = "%s0000%03d" % (array, int(m.group(1)))
                back[name] = m.group(0)
                return name
            body = re.sub(r"\b%s\[(\d+)u\]" % array, named, body)
    return body


def one_lookup(msl):
    found = functions(msl)
    hashes = [n for n, (s, lp, rp, bs, be) in found.items() if "2166136261u" in msl[bs:be] and n != "main0"]
    if len(hashes) != 1:
        return msl, {"calls": 0, "why": "%d hash functions" % len(hashes)}
    call = re.compile(r"(?<![\w.])%s\(" % hashes[0])
    by_reference = [n for n, (s, lp, rp, bs, be) in found.items() if re.search(r"\bthread (?!const)[^,&]*&", msl[lp:rp])]
    before = after = 0
    for name, (s, lp, rp, bs, be) in sorted(found.items(), key=lambda f: -f[1][3]):
        if name == hashes[0] or not call.search(msl, bs, be):
            continue
        head, back = msl[lp + 1:rp - 1], {}
        body = _registers(head + ")\n" + msl[bs:be], back).split("\n")[head.count("\n") + 1:]
        inputs = {}                                             # name -> whether it keeps its value: a reference to the thread's own does not
        for part in _arguments(head):
            of = NAME.findall(part.split("[[")[0])[-1:]
            if of and not re.search(r"(?<!const )\b(?:threadgroup|device) (?!const)[^,]*[&*]", part):
                inputs[of[0]] = not re.search(r"\bthread (?!const)[^,]*&", part)
        b = _Body(body, inputs, by_reference)
        for name_, register in back.items():
            array = register.split("[")[0]
            if array in b.declared:
                b.declared[name_] = b.declared[array]
        sites = []                                              # (where it is to stand, its line, its words, their sources)
        for i, line in enumerate(body):
            for m in call.finditer(line):
                before += 1
                text = line[m.start():_closing(line, m.end() - 1) + 1]
                words = _arguments(text[text.index("(") + 1:-1])
                k = b.key(words, i)
                to = b.place(i, k[0]) if k else i
                if k and not k[1]:                              # the same words in the same place have the same answer, no others
                    k = ((to,) + k[0], False) if to != i else None
                sites.append((to, i, text, k and k[0]))
        known, new, swap = {}, {}, {}
        for n, (to, at, text, key) in sorted(enumerate(sites), key=lambda s: (s[1][0], s[1][1])):
            if key is None:
                after += 1
                continue
            block = b.block_of[to]
            answer = next((v for line, where, v in known.get(key, ()) if b.inside(block, where)), None)
            if answer is None:
                after += 1
                answer = "_%s_lookup%d" % (name.strip("_"), n)
                known.setdefault(key, []).append((to, block, answer))
                new.setdefault(to, []).append("uint %s = %s(%s);" % (answer, hashes[0], ", ".join(w for w in key if isinstance(w, str))))
            swap.setdefault(at, []).append((text, answer))
        out = []
        for i, line in enumerate(body):
            space = line[:len(line) - len(line.lstrip())]
            out += [space + n for n in new.get(i, ())]
            for text, answer in swap.get(i, ()):
                line = line.replace(text, answer, 1)
            out.append(line)
        text = "\n".join(out)
        if back:
            text = re.sub(r"\b_\d+0000\d{3}\b", lambda m: back.get(m.group(0), m.group(0)), text)
        msl = msl[:bs] + text + msl[be:]
    return msl, {"calls": before, "left": after}


# The lookup as rdna2spirv.py writes it (desc_lookup): the table's mask, then entries of ten words, the first eight a descriptor's, then its place.
PROBE = re.compile(r"(uint _\d+\(((?:uint _\d+, ){8})(?:const )?device _\d+& (_\d+)\))\n\{\n(?: +uint _\d+ = 0u;\n)*"
                   r"    uint (_\d+) = (spvDescriptorFmix32\([^;]*?\));\n(.*?)\n\}\n", re.S)
PROBE_PARTS = ((r"\bfor \(;;\)", 1), (r"= \(\(_\d+ \+ _\d+\) & %s\._m0\[0u\]\) \* 10u;", 1), (r"= %s\._m0\[_\d+ \+ 9u\];", 1), (r" < 8u\)", 1), (r"\b%s\b", 10))
SHORT = """%s
{
    const uint h = %s;
    const uint4 a = uint4(%s), b = uint4(%s);
    const uint m = %s._m0[0u];
    const device uint* e = &%s._m0[(h & m) * 10u + 1u];
    uint r = e[8];
    bool found = all((uint4(e[0], e[1], e[2], e[3]) == a) & (uint4(e[4], e[5], e[6], e[7]) == b));
    if (!found)
    {
        r = 0u;
        for (uint i = 1u; i < 8u && !found; i++)
        {
            const device uint* f = &%s._m0[((h + i) & m) * 10u + 1u];
            found = all((uint4(f[0], f[1], f[2], f[3]) == a) & (uint4(f[4], f[5], f[6], f[7]) == b));
            r = found ? f[8] : 0u;
        }
    }
    return r;
}
"""


def short_lookup(msl):
    m = PROBE.search(msl)
    if not m:
        return msl, {"short": 0}
    words, table = NAME.findall(m.group(2)), m.group(3)
    parts = PROBE_PARTS + tuple((r"%%s\._m0\[_\d+ \+ %du\] == %s\b" % (k + 1, w), 1) for k, w in enumerate(words))
    if any(len(re.findall(p % table if "%s" in p else p, m.group(6))) != n for p, n in parts):
        return msl, {"short": 0}
    new = SHORT % (m.group(1), m.group(5), ", ".join(words[:4]), ", ".join(words[4:]), table, table, table)
    return msl[:m.start()] + new + msl[m.end():], {"short": 1}


if __name__ == "__main__":
    text, info = one_lookup(open(sys.argv[1]).read())
    text = short_lookup(text)[0]
    open(sys.argv[2], "w").write(text)
    print(info)
