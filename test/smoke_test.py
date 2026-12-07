#!/usr/bin/env python3
"""Cross-checks ducos1a_hash() against hashlib.sha1(prevHash + str(nonce)).
Usage: python3 test/smoke_test.py ./host_test
"""
import hashlib, random, subprocess, sys

exe = sys.argv[1] if len(sys.argv) > 1 else "./host_test"
random.seed(1234)
prev_hashes = [
    "ba29a15896fd2d792d5c4b60668bf2b9feebc51d",
    "0" * 40,
    "f" * 40,
] + ["".join(random.choice("0123456789abcdef") for _ in range(40)) for _ in range(20)]
nonces = [0, 1, 9, 10, 99, 100, 999, 1000, 65500, 65501, 999999999,
          1000000000, 4294967295] + [random.randrange(0, 2**32) for _ in range(300)]

cases = [(p, n) for p in prev_hashes for n in nonces]
inp = "".join(f"{p} {n}\n" for p, n in cases)
out = subprocess.run([exe, "--hash"], input=inp, capture_output=True, text=True, check=True).stdout.split()

if len(out) != len(cases):
    sys.exit(f"FAIL: expected {len(cases)} digests, got {len(out)}")
bad = [(p, n, g, hashlib.sha1(f"{p}{n}".encode()).hexdigest())
       for (p, n), g in zip(cases, out) if g != hashlib.sha1(f"{p}{n}".encode()).hexdigest()]
if bad:
    for p, n, got, want in bad[:5]:
        print(f"MISMATCH prev={p} nonce={n}\n  got  {got}\n  want {want}")
    sys.exit(f"FAIL: {len(bad)}/{len(cases)} digests differ")
print(f"ok:   {len(cases)} digests match hashlib.sha1")
