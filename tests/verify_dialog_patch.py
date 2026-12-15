#!/usr/bin/env python3
"""verify_dialog_patch.py MANXTT.EXE - checks that every byte the v43 dialog-centring patches expect is present in the exe (run on the user's exe)."""
import sys
d = open(sys.argv[1], 'rb').read()
off = lambda va: va - 0x410000 + 0x400
sites = [(0x411044, b'\xa1'), (0x411045, b'\x60\xe9\x48\x00')] + [(v, b'\x40\x01') for v in (0x42e4d6, 0x42e507, 0x42e578, 0x42e5a9, 0x42e5e9, 0x42e635, 0x42e667)] \
    + [(v, b'\x40\x01\x00\x00') for v in (0x436fe8, 0x4370ab, 0x437117, 0x4376ca, 0x4377ee)] + [(v, b'\x00\x00\xa0\x43') for v in (0x437070, 0x437786)] + [(0x43877e, b'\xc8\x00'), (0x4396de, b'\x00\x01'), (0x439744, b'\xe0\x00'), (0x439777, b'\xf0\x00'), (0x4397bf, b'\x10\x01'), (0x43702d, b'\x50\x00'), (0x437702, b'\x50\x00'), (0x437735, b'\x50\x00'), (0x43871e, b'\xf0\x00'), (0x435417, b'\x24'), (0x4354c5, b'\x24')]
bad = [hex(v) for v, o in sites if d[off(v):off(v) + len(o)] != o]
print("OK: all %d sites match" % len(sites) if not bad else "MISMATCH at " + ", ".join(bad)); sys.exit(1 if bad else 0)
