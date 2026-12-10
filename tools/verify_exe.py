#!/usr/bin/env python3
"""Check that a user-supplied executable is one of the supported originals.

Usage: python tools/verify_exe.py /path/to/MANXTT.EXE
Exit code 0 = supported, 1 = unknown/unsupported.
"""
import hashlib, json, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def verify(path, known_json=None):
    known_json = known_json or os.path.join(HERE, "known_hashes.json")
    with open(known_json) as f:
        known = {k: v for k, v in json.load(f).items() if not k.startswith("_")}
    digest = sha256_file(path)
    for name, info in known.items():
        if info["sha256"].lower() == digest:
            return True, name, digest
    return False, None, digest


def main(argv):
    if len(argv) != 2:
        print(__doc__)
        return 2
    ok, name, digest = verify(argv[1])
    if ok:
        print(f"OK: {name} ({digest})")
        return 0
    print(f"UNSUPPORTED: sha256 {digest}")
    print("This file is not one of the supported originals listed in tools/known_hashes.json.")
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
