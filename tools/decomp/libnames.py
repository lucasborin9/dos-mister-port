#!/usr/bin/env python3
"""Name DoS's library functions after the decompiled NitroSDK/NitroSystem/C library sources (M1b).

The Metrowerks compiler isn't available, so the sources can't be compiled and compared byte for byte. This matches
structure instead:
- C side: for each function in the sources, the functions it calls (in order) and the hardware registers and
  memory regions it names (reg_*/REG_*_ADDR/HW_* macros, resolved from the SDK's headers to addresses).
- DoS side: for each library function (tools/decomp/libsplit.py's blocks), its calls (bl/blx/b, in order) and the
  I/O and video addresses in its literal pools.
- Seeds: names dsd already gave (BIOS calls, FS_LoadOverlay...), then functions whose register set (two or more
  addresses) belongs to exactly one function on each side.
- Propagation: a matched pair's call lists are aligned (gaps allowed: inlined calls, calls compiled out of a final
  ROM); unmatched functions that line up are candidates, accepted when a candidate has the most votes on both sides.

    python3 -I tools/decomp/libnames.py <dsd dis dir> <source dir>... [--out names.txt] [--lib-start 0x0204fd54]

Writes "address name library evidence" lines (addresses and the sources' names only: no ROM data).
"""
import argparse
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import libsplit  # noqa: E402

IO_LO, IO_HI = 0x04000000, 0x04FFFFFF
VID_LO, VID_HI = 0x05000000, 0x07FFFFFF

# ---- C side ------------------------------------------------------------------------------------------------------
DEFINE_RE = re.compile(r"^\s*#\s*define\s+(\w+)\s+(.+?)\s*(?://.*|/\*.*)?$")
FUNC_HEAD_RE = re.compile(r"^(?:asm\s+)?(?:[A-Za-z_][\w\s\*]*?[\s\*])?(\w+)\s*\(([^;{}]*)\)\s*(?:\{|$)")
IDENT_CALL_RE = re.compile(r"\b([A-Za-z_]\w*)\s*\(")
IDENT_RE = re.compile(r"\b([A-Za-z_]\w*)\b")
ASM_BL_RE = re.compile(r"\bbl[x]?\s+([A-Za-z_]\w*)")
KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "else", "do", "case", "defined"}


def resolve_defines(roots):
    """Numeric value of every object-like macro whose expansion evaluates to an integer (registers, HW_ regions)."""
    raw = {}
    for root in roots:
        for d, _, files in os.walk(root):
            for fn in files:
                if not fn.endswith(".h"):
                    continue
                with open(os.path.join(d, fn), errors="replace") as f:
                    for line in f:
                        m = DEFINE_RE.match(line)
                        if m and "(" not in m.group(1):
                            raw.setdefault(m.group(1), m.group(2))
    values = {}

    def value(name, depth=0):
        if name in values:
            return values[name]
        if depth > 20 or name not in raw:
            return None
        expr = raw[name]
        # reg_X (*(REGType32v *) REG_X_ADDR): the address it names
        m = re.match(r"\(\s*\*\s*\(\s*\w+\s*\*\s*\)\s*(\w+)\s*\)$", expr)
        if m:
            v = value(m.group(1), depth + 1)
            values[name] = v
            return v
        expr = re.sub(r"\(\s*(?:u32|u16|u8|s32|int|unsigned|void\s*\*|REGType\w*\s*\*?)\s*\)", "", expr)
        expr = re.sub(r"(\d)[uUlL]+\b", r"\1", expr)

        def sub(mm):
            v = value(mm.group(1), depth + 1)
            return str(v) if v is not None else "None"
        expr2 = IDENT_RE.sub(lambda mm: mm.group(1) if re.fullmatch(r"0[xX][0-9a-fA-F]+|\d+", mm.group(1)) else sub(mm), expr)
        try:
            v = eval(expr2, {"__builtins__": {}}, {}) if "None" not in expr2 else None
        except Exception:
            v = None
        if v is not None and not isinstance(v, int):
            v = None
        values[name] = v
        return v

    for name in list(raw):
        value(name)
    return {k: v for k, v in values.items() if v is not None}


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


INLINE = set()


def c_functions(roots):
    """name -> (library, body text) for every function defined in the .c files under roots."""
    out = {}
    for root in roots:
        for d, _, files in os.walk(root):
            for fn in files:
                if not (fn.endswith(".c") or fn.endswith(".h")):
                    continue
                header = fn.endswith(".h")
                path = os.path.join(d, fn)
                rel = os.path.relpath(path, root)
                lib = os.path.basename(root.rstrip("/")) + ":" + rel.split(os.sep)[1 if rel.startswith("libraries") else 0]
                text = strip_comments(open(path, errors="replace").read())
                lines = text.split("\n")
                i = 0
                while i < len(lines):
                    line = lines[i]
                    if line[:1] in (" ", "\t", "#", "}", "{", "") or ";" in line.split("(")[0]:
                        i += 1
                        continue
                    # A definition: a head at column 0, its parameter list possibly over several lines, then '{'
                    head = line
                    j = i
                    while "(" in head and head.count("(") > head.count(")") and j + 1 < len(lines):
                        j += 1
                        head += " " + lines[j].strip()
                    k = j
                    nxt = head
                    if "{" not in head:
                        k = j + 1
                        while k < len(lines) and not lines[k].strip():
                            k += 1
                        if k >= len(lines) or not lines[k].strip().startswith("{"):
                            i = j + 1
                            continue
                        nxt = head + " {"
                    m = FUNC_HEAD_RE.match(nxt.strip())
                    if not m or m.group(1) in KEYWORDS:
                        i = j + 1
                        continue
                    name = m.group(1)
                    depth = 0
                    body = []
                    started = False
                    end = k
                    for end in range(j if "{" in head else k, len(lines)):
                        l2 = lines[end]
                        depth += l2.count("{") - l2.count("}")
                        body.append(l2)
                        if "{" in l2:
                            started = True
                        if started and depth <= 0:
                            break
                    if header and "inline" not in head:
                        i = end + 1
                        continue
                    if header:
                        INLINE.add(name)
                        out.setdefault(name, (lib, "\n".join(body)))
                    else:
                        out[name] = (lib, "\n".join(body))
                    i = end + 1
    return out


def c_features(funcs, defines):
    names = set(funcs)
    feats = {}
    for name, (lib, body) in funcs.items():
        calls = []
        for m in IDENT_CALL_RE.finditer(body):
            t = m.group(1)
            if t in names and t != name:
                calls.append(t)
        for m in ASM_BL_RE.finditer(body):
            if m.group(1) in names:
                calls.append(m.group(1))
        regs = set()
        for m in IDENT_RE.finditer(body):
            v = defines.get(m.group(1))
            if v is not None and (IO_LO <= v <= IO_HI) and (m.group(1).startswith("reg_") or m.group(1).endswith("_ADDR")):
                regs.add(v)
        feats[name] = {"lib": lib, "calls": calls, "regs": set(regs)}
    # Inline functions vanish into their callers: their calls and registers become the caller's
    def expand(name, depth=0, seen=None):
        f = feats[name]
        if "done" in f:
            return f
        out_calls, regs = [], set(f["regs"])
        for c in f["calls"]:
            if c in INLINE and depth < 8:
                g = expand(c, depth + 1)
                out_calls.extend(g["calls"])
                regs |= g["regs"]
            else:
                out_calls.append(c)
        f["calls"], f["regs"], f["done"] = dedup(out_calls), regs, True
        return f
    for name in list(feats):
        expand(name)
    for f in feats.values():
        f["regs"] = frozenset(f["regs"])
    return {n: f for n, f in feats.items() if n not in INLINE}


def dedup(seq):
    out = []
    for x in seq:
        if not out or out[-1] != x:
            out.append(x)
    return out


# ---- DoS side ----------------------------------------------------------------------------------------------------
NUM_RE = re.compile(r"^(?:0x[0-9a-fA-F]+|\d+)$")


def dos_features(asm_dir, lib_start):
    funcs, calls, words = libsplit.parse(asm_dir)
    addr = {n: a for n, (a, m) in funcs.items()}
    mod = {n: m for n, (a, m) in funcs.items()}
    game_start = addr["main"]

    def is_lib(n):
        if mod[n] == "main":
            return addr[n] >= lib_start or addr[n] < game_start
        return mod[n] in ("itcm", "dtcm")
    feats = {}
    for n in funcs:
        if not is_lib(n):
            continue
        regs = set()
        for w in words.get(n, ()):
            if NUM_RE.match(w):
                v = int(w, 0)
                if IO_LO <= v <= IO_HI:
                    regs.add(v)
        feats[n] = {"addr": addr[n], "module": mod[n],
                    "calls": dedup([c for c in calls.get(n, []) if c in funcs and c != n]),
                    "regs": frozenset(regs)}
    return feats, addr


# ---- Matching ----------------------------------------------------------------------------------------------------
def align(a, b, score):
    """Global alignment of two call lists; returns the aligned index pairs."""
    n, m = len(a), len(b)
    if n == 0 or m == 0:
        return []
    S = [[0.0] * (m + 1) for _ in range(n + 1)]
    for i in range(1, n + 1):
        for j in range(1, m + 1):
            s = score(a[i - 1], b[j - 1])
            S[i][j] = max(S[i - 1][j], S[i][j - 1], S[i - 1][j - 1] + s if s > 0 else -1e9)
    pairs = []
    i, j = n, m
    while i > 0 and j > 0:
        s = score(a[i - 1], b[j - 1])
        if s > 0 and S[i][j] == S[i - 1][j - 1] + s:
            pairs.append((i - 1, j - 1))
            i -= 1
            j -= 1
        elif S[i][j] == S[i - 1][j]:
            i -= 1
        else:
            j -= 1
    return pairs[::-1]


def match(D, C, seeds):
    d2c = dict(seeds)
    c2d = {c: d for d, c in d2c.items()}
    evidence = {d: "seed" for d in d2c}
    # Register seeds: a set of two or more addresses that only one function on each side has
    by_regs_d = collections.defaultdict(list)
    by_regs_c = collections.defaultdict(list)
    for d, f in D.items():
        if len(f["regs"]) >= 2:
            by_regs_d[f["regs"]].append(d)
    for c, f in C.items():
        if len(f["regs"]) >= 2:
            by_regs_c[f["regs"]].append(c)
    # Each DoS function's best source function by register overlap (the DoS side may show only a base address,
    # so the share of DoS's addresses the source names counts, plus the Jaccard index), kept when it is mutual and
    # clearly ahead of the next
    def sim(rd, rc):
        inter = len(rd & rc)
        if not inter:
            return 0.0
        return 0.5 * inter / len(rd) + 0.5 * inter / len(rd | rc)
    best_d, best_c = {}, collections.defaultdict(lambda: (0.0, None))
    creg = [(c, f["regs"]) for c, f in C.items() if f["regs"]]
    for d, f in D.items():
        if len(f["regs"]) < 2 or d in d2c:
            continue
        scored = sorted(((sim(f["regs"], rc), c) for c, rc in creg), reverse=True)
        if not scored or scored[0][0] < 0.6:
            continue
        if len(scored) > 1 and scored[1][0] > scored[0][0] - 0.15:
            continue
        best_d[d] = scored[0]
        if scored[0][0] > best_c[scored[0][1]][0]:
            best_c[scored[0][1]] = (scored[0][0], d)
    for d, (v, c) in best_d.items():
        if best_c[c][1] == d and c not in c2d:
            d2c[d] = c
            c2d[c] = d
            evidence[d] = f"registers({v:.2f})"

    def compatible(d, c):
        rd, rc = D[d]["regs"], C[c]["regs"]
        if rd and rc and not (rd & rc):
            return False
        return True

    for rnd in range(30):
        votes = collections.defaultdict(collections.Counter)
        for d, c in list(d2c.items()):
            a, b = D[d]["calls"], C[c]["calls"]

            def score(x, y):
                if x in d2c:
                    return 3.0 if d2c[x] == y else 0.0
                if y in c2d:
                    return 0.0
                return 1.0 if (x in D and y in C and compatible(x, y)) else 0.0
            for i, j in align(a, b, score):
                x, y = a[i], b[j]
                if x not in d2c and y not in c2d and x in D:
                    votes[x][y] += 1
        added = 0
        # Best candidates both ways
        best_for_c = collections.defaultdict(lambda: (0, None))
        for x, cnt in votes.items():
            for y, v in cnt.items():
                if v > best_for_c[y][0]:
                    best_for_c[y] = (v, x)
        for x, cnt in sorted(votes.items(), key=lambda kv: -max(kv[1].values())):
            (y, v), *rest = cnt.most_common()
            if rest and rest[0][1] == v:
                continue
            if best_for_c[y][1] != x or y in c2d or x in d2c:
                continue
            d2c[x] = y
            c2d[y] = x
            evidence[x] = f"calls(r{rnd},{v})"
            added += 1
        if not added:
            break
    return d2c, evidence


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("asm")
    ap.add_argument("sources", nargs="+")
    ap.add_argument("--out")
    ap.add_argument("--lib-start", default="0x0204fd54")
    args = ap.parse_args()
    D, addr = dos_features(args.asm, int(args.lib_start, 0))
    defines = resolve_defines([os.path.join(s, "include") if os.path.isdir(os.path.join(s, "include")) else s
                               for s in args.sources])
    cf = c_functions(args.sources)
    C = c_features(cf, defines)
    print(f"DoS library functions: {len(D)} ({sum(1 for f in D.values() if f['regs'])} with I/O addresses)")
    print(f"source functions: {len(C)} ({sum(1 for f in C.values() if f['regs'])} with registers), "
          f"{len(defines)} numeric macros")
    # Seeds: names dsd gave that the sources define (BIOS calls are SVC_<name> there)
    seeds = {}
    for d in D:
        if d.startswith("func_") or d.startswith("data_"):
            continue
        for cand in (d, "SVC_" + d):
            if cand in C:
                seeds[d] = cand
                break
    print(f"seeds from dsd's names: {len(seeds)}")
    d2c, ev = match(D, C, seeds)
    libs = collections.Counter(C[c]["lib"].split(":")[0] for c in d2c.values())
    print(f"named: {len(d2c)} of {len(D)}  by source: {dict(libs)}")
    print("by evidence:", dict(collections.Counter(e.split("(")[0] for e in ev.values())))
    # Where the named functions sit: per 4 KiB of main, which libraries
    blocks = collections.defaultdict(collections.Counter)
    for d, c in d2c.items():
        if D[d]["module"] == "main":
            blocks[D[d]["addr"] >> 12][C[c]["lib"]] += 1
    print("named functions per 16 KiB block of main (library:module counts):")
    agg = collections.defaultdict(collections.Counter)
    for b, cnt in blocks.items():
        agg[b >> 2].update(cnt)
    for b in sorted(agg):
        top = ", ".join(f"{k.split(':', 1)[1]}:{v}" for k, v in agg[b].most_common(4))
        print(f"  0x{b << 14:08x}  {sum(agg[b].values()):3d}  {top}")
    if args.out:
        with open(args.out, "w") as f:
            for d in sorted(D, key=lambda n: D[n]["addr"]):
                c = d2c.get(d)
                f.write(f"0x{D[d]['addr']:08x} {D[d]['module']} {c or '-'} {C[c]['lib'] if c else '-'} {ev.get(d, '-')}\n")
        print(f"wrote {args.out}")


if __name__ == "__main__":
    main()
