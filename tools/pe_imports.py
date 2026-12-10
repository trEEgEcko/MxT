#!/usr/bin/env python3
"""List sections, imports and exports of a 32-bit PE file (no third-party modules).

Usage: python tools/pe_imports.py FILE.EXE [--md]
"""
import struct, sys


def parse(path):
    d = open(path, "rb").read()
    pe = struct.unpack_from("<I", d, 0x3C)[0]
    nsec = struct.unpack_from("<H", d, pe + 6)[0]
    optsz = struct.unpack_from("<H", d, pe + 20)[0]
    opt = pe + 24
    dd = opt + 96
    exp_rva, _ = struct.unpack_from("<II", d, dd)
    imp_rva, _ = struct.unpack_from("<II", d, dd + 8)
    so = opt + optsz
    secs = []
    for i in range(nsec):
        n, vs, va, rs, ro = struct.unpack_from("<8sIIII", d, so + i * 40)
        secs.append((n.rstrip(b"\0").decode("latin1"), va, max(vs, rs), ro, rs))

    def r2o(r):
        for _, va, vs, ro, _ in secs:
            if va <= r < va + vs:
                return ro + (r - va)
        return None

    def cstr(o):
        return d[o:d.index(b"\0", o)].decode("latin1")

    imports = {}
    o = r2o(imp_rva) if imp_rva else None
    while o is not None:
        oft, _, _, name, ft = struct.unpack_from("<IIIII", d, o)
        if name == 0:
            break
        dll, fns = cstr(r2o(name)), []
        t = r2o(oft or ft)
        while True:
            v = struct.unpack_from("<I", d, t)[0]
            if v == 0:
                break
            fns.append("#%d" % (v & 0xFFFF) if v & 0x80000000 else cstr(r2o(v) + 2))
            t += 4
        imports.setdefault(dll.lower(), []).extend(fns)
        o += 20
    exports = []
    if exp_rva:
        eo = r2o(exp_rva)
        nn = struct.unpack_from("<I", d, eo + 24)[0]
        names = r2o(struct.unpack_from("<I", d, eo + 32)[0])
        exports = [cstr(r2o(struct.unpack_from("<I", d, names + 4 * i)[0])) for i in range(nn)]
    return secs, imports, exports


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    md = "--md" in argv
    secs, imports, exports = parse(argv[1])
    if md:
        for dll, fns in imports.items():
            print(f"### {dll} ({len(fns)})\n\n`" + "`, `".join(fns) + "`\n")
    else:
        for n, va, vs, ro, rs in secs:
            print(f"section {n:8s} rva={va:#x} size={vs:#x} raw={rs:#x}")
        for dll, fns in imports.items():
            print(f"{dll} ({len(fns)}): " + ", ".join(fns))
        if exports:
            print("exports:", ", ".join(exports))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
