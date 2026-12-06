"""Debug labels -> their variables -> the functions that use them (Xbox Default.xbe, raw bytes).

The game registers debug-menu options, statistics counters and profiler timers as
(label, &variable): "GRAPHICS/NOAM/Draw Shadows", "Shadows Drawn", "Render World"...
The function that reads such a setting or bumps such a counter is the drawing pass the label
names. Ghidra did not create references for many of these operands, so this works on the bytes:

  1. every label string in .rdata / .data containing one of the words;
  2. its uses: 32-bit immediates / displacements equal to its address, in code or in data tables;
  3. its variables: other 32-bit values within +-24 bytes of a use that point into .data / .bss;
  4. the users: code sites holding a variable's address, mapped to functions with the Ghidra
     export (ghidra/graph/xbox.tsv: entry, name, size, ...).

    python -I tools/xbox/xbe_labels.py <Default.xbe> <xbox.tsv> <word,word,...> > out.tsv

Output lines: label, label VA, use site, variable VA, user function, user site. Heuristic: a
window can pick up an unrelated global; docs/xbox-render-functions.md keeps only names with
consistent evidence.
"""
import bisect
import re
import struct
import sys


def main():
    d = open(sys.argv[1], 'rb').read()
    base = struct.unpack_from('<I', d, 0x104)[0]
    ns = struct.unpack_from('<I', d, 0x11C)[0]
    sh = struct.unpack_from('<I', d, 0x120)[0] - base
    secs = []
    for i in range(ns):
        fl, va, vs, ra, rs, na = struct.unpack_from('<6I', d, sh + i * 56)
        no = na - base
        name = d[no:d.index(b'\0', no)].decode('latin1')
        secs.append((name, va, vs, ra, rs))
    sec = {s[0]: s for s in secs}

    def rng(name):
        n, va, vs, ra, rs = sec[name]
        return va, va + vs

    text_lo, text_hi = 0x12000, 0x114ac0
    data_lo, data_hi = rng('.data')
    words = sys.argv[3].split(',')

    funcs = []
    for line in open(sys.argv[2], encoding='latin1'):
        f = line.split('\t')
        if len(f) >= 3 and re.match(r'^[0-9a-f]{8}$', f[0]):
            funcs.append((int(f[0], 16), int(f[2])))
    funcs.sort()
    starts = [a for a, _ in funcs]

    def func_of(va):
        i = bisect.bisect_right(starts, va) - 1
        if i >= 0 and va < funcs[i][0] + max(funcs[i][1], 1) + 16:
            return funcs[i][0]
        return None

    # every aligned/unaligned 32-bit value in code and data -> where it occurs
    def occurrences(value, lo, hi):
        pat = struct.pack('<I', value)
        out = []
        for n, va, vs, ra, rs in secs:
            if va + rs <= lo or va >= hi:
                continue
            blob = d[ra:ra + rs]
            for m in re.finditer(re.escape(pat), blob):
                out.append(va + m.start())
        return out

    def dword_at(va):
        for n, sva, vs, ra, rs in secs:
            if sva <= va < sva + rs - 3:
                return struct.unpack_from('<I', d, ra + va - sva)[0]
        return None

    labels = []
    for name in ('.rdata', '.data'):
        n, va, vs, ra, rs = sec[name]
        blob = d[ra:ra + rs]
        for m in re.finditer(rb'[\x20-\x7e]{6,}\x00', blob):
            s = m.group()[:-1].decode('latin1')
            if any(w in s for w in words):
                for k in range(0, min(4, len(s))):
                    labels.append((s[k:], va + m.start() + k))

    for s, sva in labels:
        uses = occurrences(sva, 0, 0xFFFFFFFF)
        for u in uses:
            seen = set()
            for k in range(-24, 25):
                if k in range(-3, 4):
                    continue
                v = dword_at(u + k)
                if v is None or not (data_lo <= v < data_hi) or v in seen:
                    continue
                if v in (x for _, x in labels):
                    continue
                seen.add(v)
                for site in occurrences(v, text_lo, text_hi):
                    f = func_of(site)
                    print('%s\t%08x\t%08x\t%08x\t%s\t%08x' % (s, sva, u, v, '%08x' % f if f else '-', site))


if __name__ == '__main__':
    main()
