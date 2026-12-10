#!/usr/bin/env python3
"""Map indirect calls/jumps through the PE import table (IAT) to API names.

Pure stdlib. Reads the game exe from a path you give; writes a report to
stdout or to --out (keep that under git-ignored generated/).
Usage: python3 tools/map_iat_calls.py MANXTT.EXE [--out generated/iat_calls.txt]
"""
import struct, sys, collections, argparse

def u16(b, o): return struct.unpack_from("<H", b, o)[0]
def u32(b, o): return struct.unpack_from("<I", b, o)[0]

def cstr(b, o):
    e = b.index(b"\0", o)
    return b[o:e].decode("latin1")

def parse(data):
    pe = u32(data, 0x3C)
    assert data[pe:pe+4] == b"PE\0\0", "not a PE"
    nsec = u16(data, pe+6)
    optsz = u16(data, pe+20)
    opt = pe + 24
    assert u16(data, opt) == 0x10B, "not PE32"
    entry = u32(data, opt+16)
    base = u32(data, opt+28)
    imp_rva = u32(data, opt+104)
    secs = []
    so = opt + optsz
    for i in range(nsec):
        o = so + i*40
        name = data[o:o+8].rstrip(b"\0").decode("latin1")
        vsz, va, rsz, rptr, chars = struct.unpack_from("<IIII", data, o+8)[0], u32(data,o+12), u32(data,o+16), u32(data,o+20), u32(data,o+36)
        secs.append((name, va, vsz, rptr, rsz, chars))
    return base, entry, imp_rva, secs

def rva2off(secs, rva):
    for n, va, vsz, rptr, rsz, ch in secs:
        if va <= rva < va + max(vsz, rsz):
            return rptr + (rva - va)
    return None

def imports(data, base, imp_rva, secs):
    """returns {iat_slot_va: 'dll!Name'}"""
    out = {}
    o = rva2off(secs, imp_rva)
    while True:
        oft, _, _, name_rva, ft = struct.unpack_from("<IIIII", data, o)
        if name_rva == 0: break
        dll = cstr(data, rva2off(secs, name_rva)).lower()
        lookup = rva2off(secs, oft or ft)
        i = 0
        while True:
            ent = u32(data, lookup + i*4)
            if ent == 0: break
            if ent & 0x80000000:
                nm = f"{dll}!#{ent & 0xFFFF}"
            else:
                nm = f"{dll}!{cstr(data, rva2off(secs, ent & 0x7FFFFFFF) + 2)}"
            out[base + ft + i*4] = nm
            i += 1
        o += 20
    return out

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("exe"); ap.add_argument("--out")
    a = ap.parse_args()
    data = open(a.exe, "rb").read()
    base, entry, imp_rva, secs = parse(data)
    iat = imports(data, base, imp_rva, secs)
    lines = []
    lines.append(f"image base 0x{base:08x}  entry 0x{base+entry:08x}  imports {len(iat)}")
    for n, va, vsz, rptr, rsz, ch in secs:
        lines.append(f"  section {n:8s} va 0x{base+va:08x} vsz 0x{vsz:06x} flags 0x{ch:08x}")
    hits = collections.defaultdict(list)   # api -> [(site_va, kind)]
    for n, va, vsz, rptr, rsz, ch in secs:
        if not ch & 0x20000000: continue  # executable only
        code = data[rptr:rptr+rsz]
        i = 0
        while True:
            i = code.find(b"\xff", i)
            if i < 0 or i + 6 > len(code): break
            op = code[i+1]
            if op in (0x15, 0x25):
                tgt = u32(code, i+2)
                if tgt in iat:
                    hits[iat[tgt]].append((base + va + i, "call" if op == 0x15 else "jmp"))
            i += 1
    # Watcom-style import thunks: 'jmp [IAT slot]' stubs; real callers do 'call rel32' to them
    thunks = {va: api for api, sl in hits.items() for va, k in sl if k == "jmp"}
    callers = collections.defaultdict(list)  # api -> [call site va]
    for n, va, vsz, rptr, rsz, ch in secs:
        if not ch & 0x20000000: continue
        code = data[rptr:rptr+rsz]
        i = 0
        while True:
            i = code.find(b"\xe8", i)
            if i < 0 or i + 5 > len(code): break
            rel = struct.unpack_from("<i", code, i+1)[0]
            tgt = (base + va + i + 5 + rel) & 0xFFFFFFFF
            if tgt in thunks:
                callers[thunks[tgt]].append(base + va + i)
            i += 1
    lines.append(f"import thunks found: {len(thunks)}  call rel32 sites into thunks: {sum(len(v) for v in callers.values())}")
    total = sum(len(v) for v in hits.values())
    lines.append(f"\nindirect call/jmp sites into IAT: {total}  distinct APIs used: {len(hits)} of {len(iat)} imported")
    unused = [v for v in iat.values() if v not in hits]
    lines.append(f"imported but no direct site found: {len(unused)}")
    lines.append("\n== by API (count, first 4 sites) ==")
    for api, s in sorted(hits.items(), key=lambda kv: (kv[0].split('!')[0], -len(kv[1]))):
        sites = " ".join(f"{x:#x}" for x, _ in s[:4])
        lines.append(f"{api:48s} {len(s):4d}  {sites}")
    lines.append("\n== real callers (via thunk) sorted by count; first 5 sites ==")
    for api, c in sorted(callers.items(), key=lambda kv: -len(kv[1])):
        lines.append(f"{api:48s} {len(c):4d}  " + " ".join(f"{x:#x}" for x in c[:5]))
    lines.append("\n== by DLL ==")
    per = collections.Counter()
    for api, s in hits.items(): per[api.split('!')[0]] += len(s)
    for d, c in per.most_common(): lines.append(f"{d:16s} {c}")
    lines.append("\n== imported, no site found ==")
    lines += [f"  {u}" for u in sorted(unused)]
    txt = "\n".join(lines)
    if a.out: open(a.out, "w").write(txt + "\n")
    print(txt)

if __name__ == "__main__":
    main()
