#!/usr/bin/env python3
"""Self-tests for the repo tools. Uses synthetic files only - no game files needed."""
import hashlib, json, os, random, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import verify_exe, leak_check  # noqa: E402


def main():
    rnd = random.Random(1234)
    with tempfile.TemporaryDirectory() as tmp:
        fake = os.path.join(tmp, "FAKE.EXE")
        blob = bytes(rnd.randrange(256) for _ in range(4096))
        open(fake, "wb").write(blob)

        # verify_exe: accepts a listed hash, rejects others
        kj = os.path.join(tmp, "k.json")
        json.dump({"FAKE.EXE": {"sha256": hashlib.sha256(blob).hexdigest()}}, open(kj, "w"))
        ok, name, _ = verify_exe.verify(fake, kj)
        assert ok and name == "FAKE.EXE"
        other = os.path.join(tmp, "OTHER.EXE")
        open(other, "wb").write(blob + b"x")
        ok, _, _ = verify_exe.verify(other, kj)
        assert not ok

        # leak_check: flags a copied run, passes clean data
        clean = os.path.join(tmp, "clean.bin")
        open(clean, "wb").write(bytes(rnd.randrange(256) for _ in range(8192)))
        leaky = os.path.join(tmp, "leaky.bin")
        open(leaky, "wb").write(b"header" + blob[1000:1100] + b"footer")
        chunks = leak_check.collect_chunks(fake)
        assert leak_check.scan(clean, chunks) == []
        assert leak_check.scan(leaky, chunks) != []
        rc = subprocess.call([sys.executable, os.path.join(HERE, "leak_check.py"), fake, "--", leaky],
                             stdout=subprocess.DEVNULL)
        assert rc == 1
    print("tools: all tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
