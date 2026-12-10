#!/usr/bin/env python3
"""Fail if build outputs contain byte runs copied from the original game files.

Usage: python tools/leak_check.py ORIGINAL_FILE [ORIGINAL_FILE ...] -- TARGET [TARGET ...]
  ORIGINAL_FILE: your own copy of the exe/data (never committed)
  TARGET:        built binaries, libraries, archives, generated sources

Detects any verbatim copy of 47+ bytes (32-byte windows sampled every 16 bytes).
Exit code 1 if anything is found.
"""
import sys

WINDOW = 32
STRIDE = 16


def collect_chunks(path):
    data = open(path, "rb").read()
    chunks = set()
    for i in range(0, len(data) - WINDOW + 1, STRIDE):
        c = data[i:i + WINDOW]
        if len(set(c)) >= 8:  # skip padding / near-constant runs
            chunks.add(c)
    return chunks


def scan(path, chunks):
    data = open(path, "rb").read()
    hits = []
    for i in range(len(data) - WINDOW + 1):
        if data[i:i + WINDOW] in chunks:
            hits.append(i)
    return hits


def main(argv):
    if "--" not in argv:
        print(__doc__)
        return 2
    k = argv.index("--")
    originals, targets = argv[1:k], argv[k + 1:]
    if not originals or not targets:
        print(__doc__)
        return 2
    chunks = set()
    for o in originals:
        chunks |= collect_chunks(o)
    bad = False
    for t in targets:
        hits = scan(t, chunks)
        if hits:
            bad = True
            print(f"LEAK: {t}: {len(hits)} matching windows, first at offsets {hits[:10]}")
        else:
            print(f"clean: {t}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
