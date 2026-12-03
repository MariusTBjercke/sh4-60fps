"""Tick hunt phase 3: a static list of the game code that may be counted per tick and is not patched.

Usage:
  python -I tools\\tickhunt\\idioms.py                    # scan -> local\\idioms.json and a summary
  python -I tools\\tickhunt\\idioms.py --list 4b2c00-4b8800   # the hits of the functions in a range

Reads the exe ([game].exe in config.local.toml) and disassembles it with dumpbin from the Visual Studio
in [build].vcvars. Needs neither the game nor Ghidra running, and writes only local\\idioms.json.

The scan runs each function once with symbolic registers and a symbolic x87 stack and records
  float   a float in memory that is stored back as a function of itself without dt
  int     an integer in memory stepped by a constant
  roll    a random number compared with something
  rand    a random number used as a value (a shake or flicker when it is made every tick)
  frame   the global tick counter 0x013DC324 masked or compared
  clip    a clip frame number (0x417F50) compared for equality
  lerp    a blend helper called with a constant factor
A hit is a candidate, not a proof: see docs/architecture/TICK-HUNT.md, phase 3.
"""
import argparse
import glob
import json
import os
import re
import struct
import subprocess
import tomllib
from collections import defaultdict

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "local", "idioms.json")
IMAGE_BASE = 0x400000

CODE_START = 0x401000
CRT_START = 0x575C00                        # C runtime and D3DX from here on: not game logic
FTOL = 0x575E30
RANDS = {0x4215D0: "rand01", 0x5771A6: "rand"}
DT_CALLS = {0x55AE60: "1/fps", 0x55AE50: "fps", 0x45E890: "dt", 0x45E8A0: "1/(1+dt)"}
DT_MEM = {0x5D5248, 0x614FEC, 0x614FF0, 0x614FF4}
VA_TICK = 0x13DC324
CLIP_FRAME = 0x417F50
BLENDS = {0x41B9C0: 3, 0x41C370: 3, 0x421D70: 3, 0x41C6C0: 3}   # helper -> index of the factor argument
# 2 pi, pi, 360, 180: wrapping an angle is not a step
WRAPS = (6.2831853, 3.14159265, 360.0, 180.0, 65536.0)


# ---------------------------------------------------------------- export

def config():
    with open(os.path.join(ROOT, "config.local.toml"), "rb") as f:
        return tomllib.load(f)


def dumpbin(exe, lo, hi):
    """The disassembly of lo..hi-1 as [(va, mnemonic, operand text)]."""
    vc = os.path.dirname(os.path.dirname(os.path.dirname(config()["build"]["vcvars"])))
    found = glob.glob(os.path.join(vc, "Tools", "MSVC", "*", "bin", "Hostx64", "x64", "dumpbin.exe"))
    if not found:
        raise SystemExit(f"no dumpbin.exe under {vc} ([build].vcvars in config.local.toml)")
    r = subprocess.run([max(found), "/nologo", "/disasm:nobytes", f"/range:{lo:#x},{hi - 1:#x}", exe],
                       capture_output=True, text=True, errors="replace")
    if "fatal error" in r.stdout or r.returncode:
        raise SystemExit(r.stdout[-400:] + r.stderr[-400:])
    out = []
    for line in r.stdout.splitlines():
        m = re.match(r"  ([0-9A-F]{8}): (\S+)\s*(.*?)\s*$", line)
        if m:
            mn = m[2].upper()
            out.append((int(m[1], 16), JCC.get(mn, mn), m[3]))
    return out


def decode(image, exe):
    """All of the game's code. A plain sweep loses its place after a jump table; every function start
    that is then not an instruction is decoded again from there until the two agree."""
    from concurrent.futures import ThreadPoolExecutor
    code = {a: (mn, o) for a, mn, o in dumpbin(exe, CODE_START, CRT_START)}
    for _ in range(3):
        want = {int(m[1], 16) for mn, o in code.values() if mn == "CALL" and (m := re.match(r"([0-9A-F]{8})$", o))}
        want |= {v for v in image.pointers(range(CODE_START, CRT_START))
                 if image.b[image.off(v) - 1] in (0xCC, 0x90, 0xC3, 0x00)}
        want = sorted(v for v in want if v % 16 == 0 and v not in code and CODE_START <= v < CRT_START)
        if not want:
            break
        with ThreadPoolExecutor(8) as ex:
            parts = list(ex.map(lambda v: dumpbin(exe, v, min(v + 96, CRT_START)), want))
        for part in parts:
            for k, (a, mn, o) in enumerate(part[:-1]):
                if a in code and k:
                    break
                for x in range(a, part[k + 1][0]):
                    code.pop(x, None)
                code[a] = (mn, o)
    return [(a, *code[a]) for a in sorted(code)]


# ---------------------------------------------------------------- input

class Image:
    def __init__(self, path):
        self.b = open(path, "rb").read()
        pe = struct.unpack_from("<I", self.b, 0x3C)[0]
        n, opt = struct.unpack_from("<H", self.b, pe + 6)[0], struct.unpack_from("<H", self.b, pe + 20)[0]
        self.sec = []
        for i in range(n):
            o = pe + 24 + opt + 40 * i
            vs, va, rs, rp = struct.unpack_from("<IIII", self.b, o + 8)
            self.sec.append((self.b[o:o + 8].rstrip(b"\0").decode(), IMAGE_BASE + va, vs, rs, rp))

    def off(self, va):
        for _, sva, _, rs, rp in self.sec:
            if sva <= va < sva + rs:
                return rp + va - sva
        return None

    def const(self, va, size):
        """The value of a float in .rdata, else None (a writable global is not a constant)."""
        r = next(s for s in self.sec if s[0] == ".rdata")
        if not r[1] <= va < r[1] + r[3]:
            return None
        v = struct.unpack_from("<f" if size == 4 else "<d", self.b, self.off(va))[0]
        return float(f"{v:.6g}")

    def pointers(self, targets):
        """Aligned code addresses in the data sections: callbacks, state tables -> where they are."""
        out = defaultdict(list)
        for name, va, _, rs, rp in self.sec:
            if name in (".rdata", ".data"):
                for i in range(0, rs - 3, 4):
                    v = struct.unpack_from("<I", self.b, rp + i)[0]
                    if v % 16 == 0 and v in targets:
                        out[v].append(va + i)
        return out


JCC = {"JE": "JZ", "JNE": "JNZ", "JPE": "JP", "JPO": "JNP"}
HEXNUM = re.compile(r"\b([0-9][0-9A-F]*)h\b", re.I)


def operands(mn, text):
    """dumpbin operands in the form the scanner reads: 0x numbers, float/double ptr, ST0."""
    text = HEXNUM.sub(lambda m: "0x" + m[1].lstrip("0").lower() if m[1].strip("0") else "0x0", text)
    text = re.sub(r"\b([0-9A-F]{8})\b", lambda m: "0x" + m[1].lstrip("0").lower(), text)
    out = []
    for o in re.split(r",\s*(?![^\[]*\])", text) if text else []:
        o = o.strip()
        m = re.match(r"(?:(\w+) ptr )?(?:[defgcs]s:)?\[(.*)\]$", o)
        if m:
            size = m[1] or "dword"
            if mn[0] == "F" and mn[1] != "I":
                size = {"dword": "float", "qword": "double"}.get(size, size)
            inner = re.sub(r"\b(e?[a-d]x|e?[sd]i|e?[sb]p)\b", lambda x: x[1].upper(), m[2])
            out.append(f"{size} ptr [{inner}]")
        elif o.startswith("st"):
            out.append("ST" + (o[3] if len(o) > 3 else "0"))
        else:
            out.append(o if o.startswith("0x") or o[:1] == "-" else o.upper())
    return out


def disassemble(image, exe):
    """Functions as (start, [(va, mnemonic, operands)]). A start is a CALL target, or an aligned address
    that the data or an immediate points at; a function ends at the next start."""
    code = decode(image, exe)
    code = [(a, mn, operands(mn, o)) for a, mn, o in code]
    at = {a for a, _, _ in code}
    starts = set(image.pointers(at))
    for a, mn, o in code:
        for x in o:
            if x.startswith("0x") and int(x, 16) in at:
                v = int(x, 16)
                if mn == "CALL" or mn in ("PUSH", "MOV") and v % 16 == 0:
                    starts.add(v)
    tables = {}                                    # jump tables: not code, and the cases are successors
    for a, mn, o in code:
        m = mn == "JMP" and o and re.match(r"dword ptr \[E..\*4\+(0x[0-9a-f]+)\]$", o[0])
        if m:
            t, cases = int(m[1], 16), []
            while True:
                off = image.off(t + 4 * len(cases))
                v = struct.unpack_from("<I", image.b, off)[0] if off else 0
                if v not in at or abs(v - a) > 0x4000 or t + 4 * len(cases) in {x for x in cases}:
                    break
                cases.append(v)
            tables[a] = (t, cases)
    holes = set()
    for t, cases in tables.values():
        holes.update(range(t, t + 4 * len(cases)))
    funcs = []
    for a, mn, o in code:
        if a in holes:
            continue
        if a in starts or not funcs:
            funcs.append((a, []))
        funcs[-1][1].append((a, mn, o))
    return funcs, {a: c for a, (_, c) in tables.items()}


def patched_ranges():
    with open(os.path.join(ROOT, "data", "sites.json"), encoding="utf-8") as f:
        sites = json.load(f)["sites"]
    return [(int(s["va"], 16), int(s["va"], 16) + s["width"], s["id"]) for s in sites]


# ---------------------------------------------------------------- symbolic values

class V:
    """base + off; leaves = what the value is made of: ('m', key), ('c', number), ('r', call), ('u', id)."""
    __slots__ = ("base", "off", "leaves", "text")

    def __init__(self, base, off=0, leaves=frozenset(), text=None):
        self.base, self.off, self.leaves, self.text = base, off, leaves, text

    def show(self):
        t = self.text or self.base
        if self.off or not t:
            t = f"{t}{'+' if self.off >= 0 and t else ''}{self.off:#x}"
        return t

    def add(self, n):
        return V(self.base, self.off + n, self.leaves, self.text)


def const(n):
    return V("", n, frozenset([("c", n)]))


def combine(op, *vs):
    leaves = frozenset().union(*(v.leaves for v in vs))
    text = f"({op.join(v.show() for v in vs)})"
    if len(text) > 220:
        text = text[:200] + "...)"
    return V(text, 0, leaves, text)


PARENT = {}
for r in "ABCD":
    for n in (f"{r}L", f"{r}H", f"{r}X"):
        PARENT[n] = f"E{r}X"
for n in ("SI", "DI", "BP", "SP"):
    PARENT[n] = "E" + n
REGS = ("EAX", "EBX", "ECX", "EDX", "ESI", "EDI", "EBP", "ESP")
MEM = re.compile(r"(?:(float|double|extended double|byte|word|dword|qword) ptr )?\[(.*)\]$")
SIZES = {"byte": 1, "word": 2, "dword": 4, "float": 4, "double": 8, "qword": 8, "extended double": 10}


def number(s):
    neg = s.startswith("-")
    s = s.lstrip("-")
    n = int(s, 16) if s.startswith("0x") else int(s)
    return -n if neg else n


class State:
    __slots__ = ("reg", "fpu", "stk", "ret", "retat")

    def __init__(self):
        self.reg = {r: V(r, 0, frozenset([("u", r)])) for r in REGS}
        self.reg["ESP"] = V("SP")
        self.fpu, self.stk, self.ret, self.retat = [], {}, None, 0

    def copy(self):
        n = State.__new__(State)
        n.reg, n.fpu, n.stk = dict(self.reg), list(self.fpu), dict(self.stk)
        n.ret, n.retat = self.ret, self.retat
        return n


def join(a, b):
    """Two paths meet. Floats become "either"; a register keeps the value that is not a constant."""
    n = a.copy()
    for i, y in enumerate(b.fpu):
        if i >= len(n.fpu):
            n.fpu.append(y)
        elif n.fpu[i].show() != y.show():
            n.fpu[i] = either(n.fpu[i], y)
    for r in REGS:
        if n.reg[r].base == "" and b.reg[r].base:
            n.reg[r] = b.reg[r]
    for k, y in b.stk.items():
        x = n.stk.get(k)
        if x is None or x.base == "" and y.base:
            n.stk[k] = y
    n.ret = n.ret or b.ret
    return n


def either(x, y):
    parts = dict.fromkeys(x.show().split(" | ") + y.show().split(" | "))
    text = " | ".join(parts)[:260]
    return V(text, 0, x.leaves | y.leaves, text)


class Scan:
    def __init__(self, image, patched, tables):
        self.tables = tables
        self.im, self.patched, self.hits, self.calls, self.refs = image, patched, [], defaultdict(set), defaultdict(set)
        self.compares = defaultdict(set)

    def site(self, *vas):
        """The id of a patch site inside one of these instructions (operands sit 1-6 bytes in)."""
        for va, nxt in vas:
            for lo, hi, sid in self.patched:
                if va <= lo < nxt:
                    return sid
        return None

    def hit(self, kind, va, **kw):
        self.hits.append(dict(kind=kind, va=va, func=self.func, **kw))

    # ---- operands
    def key(self, st, inner):
        base, off, leaves = [], 0, set()
        for sign, part in re.findall(r"([+-]?)\s*([^+\-\s]+(?:\*(?:0x)?[0-9a-f]+)?)", inner.replace("+ -", "- ")):
            s = -1 if sign == "-" else 1
            if part[0].isdigit():
                off += s * number(part)
                continue
            r, _, mul = part.partition("*")
            v = st.reg.get(PARENT.get(r, r))
            if v is None:
                base.append(part)
            elif mul and number(mul) != 1:
                base.append(f"{v.show()}*{number(mul)}")
            else:
                if v.base:
                    base.append(v.base)
                off += v.off
        return "+".join(sorted(base)), off

    def load(self, st, size, inner, isfloat):
        b, off = self.key(st, inner)
        if not b:
            off &= 0xFFFFFFFF
            if isfloat:
                c = self.im.const(off, size)
                if c is not None:
                    return V(f"{c:g}", 0, frozenset([("c", c)]))
        if b == "SP":
            v = st.stk.get(off)
            if v is not None:
                return v
            k = f"arg{off // 4}" if off > 0 else f"loc{off:#x}"
            return V(k, 0, frozenset([("u", k)]))
        k = f"[{b}{off:+#x}]" if b else f"[{off:#x}]"
        return V(k, 0, frozenset([("m", k)]), k)

    def store(self, st, va, size, inner, v, how):
        b, off = self.key(st, inner)
        if b == "SP":
            st.stk[off] = v
            return
        if not b:
            off &= 0xFFFFFFFF
        k = f"[{b}{off:+#x}]" if b else f"[{off:#x}]"
        if ("m", k) not in v.leaves or v.show() == k:
            return
        if how == "int":
            if v.base == k:
                self.hit("int", va, key=k, off=off, expr=f"{v.off:+d}", step=v.off, stack_loop=False)
        else:
            consts = sorted(x for t, x in v.leaves if t == "c")
            dt = any((t == "r" and x in DT_CALLS) or (t == "m" and x in DTKEYS) for t, x in v.leaves)
            other = sorted(str(x if t != "r" else f"call {x:#x}") for t, x in v.leaves
                           if t not in ("c", "at") and (t, x) != ("m", k))
            self.hit("float", va, key=k, off=off, expr=v.show(), consts=consts, other=other, dt=dt)

    def value(self, st, op, isfloat=False):
        m = MEM.match(op)
        if m:
            return self.load(st, SIZES.get(m[1] or "dword", 4), m[2], isfloat)
        r = PARENT.get(op, op)
        if r in st.reg:
            return st.reg[r]
        if re.match(r"-?(0x[0-9a-f]+|\d+)$", op, re.I):
            return const(number(op))
        return V(op, 0, frozenset([("u", op)]))

    def st(self, st, i):
        while len(st.fpu) <= i:
            c = st.ret
            made = [("r", c)] + ([("at", st.retat)] if c in RANDS else []) if c else [("u", "fpu")]
            st.fpu.append(V(f"R{c:x}" if c else "?", 0, frozenset(made)))
        return len(st.fpu) and st.fpu[i]

    def setst(self, st, i, v):
        self.st(st, i)
        st.fpu[i] = v

    # ---- events
    def compare(self, st, va, a, b, how, nxt=None):
        leaves = a.leaves | b.leaves
        for c, name in RANDS.items():
            if ("r", c) in leaves:
                self.hit("roll", va, source=name, calls=sorted(x for t, x in leaves if t == "at"), expr=f"{a.show()} ? {b.show()}",
                         dt=any(t == "r" and x in DT_CALLS for t, x in leaves))
        tk = ("m", f"[{VA_TICK:#x}]")
        if tk in leaves:
            self.hit("frame", va, expr=f"{a.show()} ? {b.show()}")
        if ("r", CLIP_FRAME) in leaves and nxt in ("JZ", "JNZ"):
            self.hit("clip", va, expr=f"{a.show()} == {b.show()}")
        for x, y in ((a, b), (b, a)):
            for t, k in x.leaves:
                if t == "m":
                    self.compares[self.func, k].add(y.show())

    # ---- one function
    def run(self, va, ins):
        self.func = va
        index = {a: i for i, (a, _, _) in enumerate(ins)}
        entry = {0: [State()]}
        st = last = None
        for i, (a, mn, ops) in enumerate(ins):
            for e in entry.pop(i, ()):
                st = join(st, e) if st is not None else e.copy()
            if st is None:                         # a switch case: only the saved registers are known
                st = State()
                for r in REGS:
                    keep = last is not None and r in ("EBX", "ESI", "EDI", "EBP", "ESP")
                    st.reg[r] = last.reg[r] if keep else V(r + "'", 0, frozenset([("u", r)]))
            nxt = next((x[1] for x in ins[i + 1:i + 7] if x[1][0] == "J"), None)
            self.step(st, a, mn, ops, nxt)
            if mn[0] == "J":
                m = ops and re.match(r"0x([0-9a-f]+)$", ops[0])
                for c in self.tables.get(a, ()):
                    if c in index and not any(e is st for e in entry.get(index[c], ())):
                        entry.setdefault(index[c], []).append(st)
                if m:
                    t = index.get(int(m[1], 16))
                    if t is not None:
                        entry.setdefault(t, []).append(st.copy())
                        if t < i and t > 0:
                            for h in self.hits:    # a backward jump over a hit: inside a loop
                                if h["func"] == va and ins[t][0] <= h["va"] <= a:
                                    h["loop"] = True
                    elif mn == "JMP":
                        self.calls[va].add(int(m[1], 16))
                last = st
                if mn == "JMP":
                    st = None
            elif mn == "RET":
                st = None

    def step(self, st, a, mn, o, nxt):
        R = st.reg
        for x in o:                                # code pointers (callbacks installed by code)
            if re.match(r"0x[0-9a-f]+$", x) and 0x401000 <= int(x, 16) < 0x5B7000 and mn in ("PUSH", "MOV"):
                self.refs[self.func].add(int(x, 16))
        if mn == "CALL":
            m = re.match(r"0x([0-9a-f]+)$", o[0])
            t = int(m[1], 16) if m else None
            if t:
                self.calls[self.func].add(t)
            sp = R["ESP"].off
            if t in RANDS and self.func not in RANDS:
                self.hit("rand", a, source=RANDS[t], calls=[a], expr=RANDS[t] + "()")
            if t in BLENDS:
                f = st.stk.get(sp + 4 * BLENDS[t])
                if f is not None and f.leaves and all(k == "c" for k, _ in f.leaves):
                    n = f.off if f.base == "" else None
                    val = struct.unpack("<f", struct.pack("<I", n & 0xFFFFFFFF))[0] if n is not None else float(f.base)
                    if 0 < val < 1:
                        self.hit("lerp", a, expr=f"{t:#x}(.., {val:.4g})", step=val)
            if t == FTOL:
                v = self.st(st, 0)
                st.fpu.pop(0)
                R["EAX"] = V(v.base, v.off, v.leaves, v.text)
                R["EDX"] = V("EDX'", 0, frozenset([("u", "edx")]))
                return
            st.fpu, st.ret = [], t
            st.retat = a
            made = [("r", t)] + ([("at", a)] if t in RANDS else [])
            R["EAX"] = V(f"R{t:x}" if t else f"Rind{a:x}", 0, frozenset(made) if t else frozenset([("u", "ind")]))
            for r in ("ECX", "EDX"):
                R[r] = V(f"{r}@{a:x}", 0, frozenset([("u", r)]))
            return
        if mn[0] == "F":
            return self.fpu(st, a, mn, o)
        if mn == "PUSH":
            v = self.value(st, o[0])
            R["ESP"] = R["ESP"].add(-4)
            st.stk[R["ESP"].off] = v
        elif mn == "POP":
            r = PARENT.get(o[0], o[0])
            if r in R and r != "ESP":
                R[r] = st.stk.get(R["ESP"].off, V(f"{r}@{a:x}", 0, frozenset([("u", r)])))
            R["ESP"] = R["ESP"].add(4)
        elif mn in ("MOV", "MOVZX", "MOVSX"):
            v = self.value(st, o[1])
            self.assign(st, a, o[0], v)
        elif mn == "LEA":
            m = MEM.match(o[1])
            b, off = self.key(st, m[2])
            self.assign(st, a, o[0], V(b, off, frozenset([("u", b)])))
        elif mn in ("ADD", "SUB", "INC", "DEC"):
            v = self.value(st, o[0])
            w = const(1) if mn in ("INC", "DEC") else self.value(st, o[1])
            sign = -1 if mn in ("SUB", "DEC") else 1
            n = v.add(sign * w.off) if w.base == "" else combine("+" if sign > 0 else "-", v, w)
            self.assign(st, a, o[0], n)
        elif mn in ("XOR", "SUB") and len(o) == 2 and o[0] == o[1]:
            self.assign(st, a, o[0], const(0))
        elif mn in ("AND", "OR", "XOR", "SHL", "SHR", "SAR", "IMUL", "SBB"):
            if o[0] == "ESP":
                return
            v = [self.value(st, x) for x in o[-2:]]
            self.assign(st, a, o[0], combine({"AND": "&", "OR": "|", "SHL": "<<", "SHR": ">>", "SAR": ">>",
                                             "IMUL": "*"}.get(mn, "^"), *v))
        elif mn in ("IDIV", "DIV"):
            v, w = R["EAX"], self.value(st, o[0])
            R["EAX"], R["EDX"] = combine("/", v, w), combine("%", v, w)
        elif mn == "CDQ":
            R["EDX"] = combine(" sign", R["EAX"])
        elif mn in ("CMP", "TEST"):
            x, y = self.value(st, o[0]), self.value(st, o[1])
            if not (mn == "TEST" and o[0] == "AH"):
                self.compare(st, a, x, const(0) if mn == "TEST" and o[0] == o[1] else y, "int", nxt)
        elif mn == "LEAVE":
            R["ESP"], R["EBP"] = R["EBP"].add(4), V("EBP")
        elif o and o[0] in PARENT or o and o[0] in R:
            r = PARENT.get(o[0], o[0])
            if r != "ESP":
                R[r] = V(f"{r}@{a:x}", 0, R[r].leaves if mn in ("NEG", "NOT") else frozenset([("u", r)]))

    def assign(self, st, a, dst, v):
        m = MEM.match(dst)
        if m:
            self.store(st, a, SIZES.get(m[1] or "dword", 4), m[2], v, "int")
        else:
            st.reg[PARENT.get(dst, dst)] = v

    def fpu(self, st, a, mn, o):
        F = st.fpu
        mem = o and MEM.match(o[0])
        sti = [int(x[2:]) for x in o if re.match(r"ST\d$", x)]
        if mn in ("FLD", "FILD"):
            v = self.st(st, sti[0]) if sti else self.value(st, o[0], mn == "FLD")
            F.insert(0, v)
        elif mn in ("FLDZ", "FLD1", "FLDPI", "FLDL2E", "FLDLN2", "FLDLG2", "FLDL2T"):
            c = {"FLDZ": 0.0, "FLD1": 1.0, "FLDPI": 3.14159}.get(mn, 0.5)
            F.insert(0, V(f"{c:g}", 0, frozenset([("c", c)])))
        elif mn in ("FST", "FSTP", "FIST", "FISTP"):
            v = self.st(st, 0)
            if mem:
                self.store(st, a, SIZES.get(mem[1] or "dword", 4), mem[2], v, "float")
            elif sti:
                self.setst(st, sti[0], v)
            if mn.endswith("P"):
                F.pop(0)
        elif mn in ("FCOM", "FCOMP", "FCOMPP", "FUCOMPP", "FUCOM", "FUCOMP", "FICOM", "FICOMP", "FTST"):
            x = self.st(st, 0)
            y = (V("0", 0, frozenset([("c", 0.0)])) if mn == "FTST" else
                 self.value(st, o[0], mn[1] != "I") if mem else self.st(st, sti[0] if sti else 1))
            self.compare(st, a, x, y, "float")
            for _ in range(2 if mn.endswith("PP") else 1 if mn.endswith("P") else 0):
                F.pop(0)
        elif mn == "FXCH":
            i = sti[-1] if sti and sti[-1] else 1
            self.st(st, i)
            F[0], F[i] = F[i], F[0]
        elif mn[:4] in ("FADD", "FSUB", "FMUL", "FDIV") or mn[:5] in ("FIADD", "FISUB", "FIMUL", "FIDIV"):
            sign = {"ADD": "+", "SUB": "-", "MUL": "*", "DIV": "/"}[re.search("ADD|SUB|MUL|DIV", mn)[0]]
            rev = mn.rstrip("P").endswith("R")
            if mem:
                x, y, d = self.st(st, 0), self.value(st, o[0], mn[1] != "I"), 0
            elif mn.endswith("P"):
                d = sti[0] if sti else 1
                x, y = self.st(st, d), self.st(st, 0)
            else:
                d, s = (sti + [1])[:2] if len(sti) == 2 else (0, sti[0] if sti else 1)
                self.st(st, max(d, s))
                x, y = self.st(st, d), self.st(st, s)
            self.setst(st, d, combine(sign, y, x) if rev else combine(sign, x, y))
            if mn.endswith("P"):
                F.pop(0)
        elif mn in ("FCHS", "FABS", "FSQRT", "FSIN", "FCOS", "FRNDINT"):
            v = self.st(st, 0)
            F[0] = V(f"{mn[1:].lower()}({v.show()})", 0, v.leaves)
        elif mn in ("FPATAN", "FYL2X", "FYL2XP1"):
            x, y = self.st(st, 1), self.st(st, 0)
            F.pop(0)
            F[0] = combine(" " + mn.lower() + " ", x, y)
        elif mn == "FSINCOS" or mn == "FPTAN":
            self.st(st, 0)
            F.insert(0, F[0])
        elif mn == "FFREE" and sti == [0] and F:
            F.pop(0)


DTKEYS = {f"[{x:#x}]" for x in DT_MEM}


# ---------------------------------------------------------------- result

def scan(exe):
    image = Image(exe)
    funcs, tables = disassemble(image, exe)
    starts = {va for va, _ in funcs}
    s = Scan(image, patched_ranges(), tables)
    ends = {}
    for va, ins in funcs:
        for (x, _, _), (y, _, _) in zip(ins, ins[1:]):
            ends[x] = y
    for va, ins in funcs:
        s.run(va, ins)
    rolled = {c for h in s.hits if h["kind"] == "roll" for c in h["calls"]}
    s.hits = [h for h in s.hits if h["kind"] != "rand" or h["va"] not in rolled]
    # A patch inside the function near the hit: the CALL or the operand the value was made from.
    body = {va: ins for va, ins in funcs}
    for h in s.hits:
        ins = body[h["func"]]
        i = next(k for k, x in enumerate(ins) if x[0] == h["va"])
        near = [(x[0], ends.get(x[0], x[0] + 5)) for x in ins[max(0, i - 12):i + 1]]
        near += [(c, c + 5) for c in h.get("calls", ())]
        near.append((h["func"], h["func"] + 5))          # a JMP at the entry covers the whole function
        h["site"] = s.site(*near)
        h["limits"] = sorted(s.compares.get((h["func"], h.get("key")), ()))[:8]
        if h["kind"] == "float":
            cs = [abs(c) for c in h["consts"]]
            wrap = any(abs(c - w) < 1e-3 * w for c in cs for w in WRAPS)
            h["class"] = ("dt" if h["dt"] else "wrap" if wrap and not h["other"] else
                          "const" if cs and not h["other"] else "const+field" if cs else "field")
    ptr = image.pointers(starts)
    return dict(hits=s.hits, calls={k: sorted(v & starts) for k, v in s.calls.items()},
                refs={k: sorted(v & starts) for k, v in s.refs.items()},
                pointers=dict(ptr), functions=len(funcs))


def show(d, lo, hi):
    for h in sorted(d["hits"], key=lambda h: h["va"]):
        if lo <= h["func"] < hi and h.get("class") not in ("dt", "wrap"):
            e = re.sub(r"\(\(\(+R5771a6&0x7fff\)<<0x10\)\|\(R5771a6>>0x1\)\)", "RAND", h["expr"])
            print(f"{h['va']:06X} in {h['func']:06X} {h['kind']}{'/' + h['class'] if 'class' in h else ''}"
                  f"{' PATCHED ' + h['site'] if h['site'] else ''}{' loop' if h.get('loop') else ''}"
                  f" {h.get('key', '')} = {e[:150]}" + (f"  limits {', '.join(h['limits'])[:70]}" if h["limits"] else ""))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", metavar="LO-HI", nargs="+", help="print the hits of functions in an address range")
    ap.add_argument("--exe")
    a = ap.parse_args()
    d = scan(a.exe or config()["game"]["exe"])
    with open(OUT, "w", encoding="utf-8") as f:
        json.dump(d, f)
    if a.list:
        for x in a.list:
            show(d, *(int(y, 16) for y in x.split("-")))
        return
    n = defaultdict(int)
    for h in d["hits"]:
        n[h["kind"], h.get("class", ""), "patched" if h["site"] else ""] += 1
    print(d["functions"], "functions")
    for k, v in sorted(n.items()):
        print(v, *k)


if __name__ == "__main__":
    main()
