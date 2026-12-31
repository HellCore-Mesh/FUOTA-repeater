#!/usr/bin/env python3
"""Creates a synthetic old/new 'firmware' pair (code-like data, inserted functions,
shifted addresses) to exercise bsdiff + LZSS + the C decoder."""
import random, struct, sys
out = sys.argv[1] if len(sys.argv) > 1 else "."
esp = len(sys.argv) > 2 and sys.argv[2] == "esp"
random.seed(42)
words = [random.getrandbits(32) for _ in range(600)]
old = bytearray()
while len(old) < (1400000 if esp else 340000):    # repetitive "instruction" stream
    old += struct.pack("<I", random.choice(words) if random.random() < 0.8 else random.getrandbits(32))
new = bytearray(old)
for pos, n in [(5000, 120), (90000, 2000), (200000, 37), (300000, 800)]:
    new[pos:pos] = bytes(random.getrandbits(8) for _ in range(n))
for i in range(0, len(new) - 4, 997):           # relocated pointers
    v = struct.unpack_from("<I", new, i)[0]
    struct.pack_into("<I", new, i, (v + 0x40) & 0xFFFFFFFF)
del new[150000:150500]
sfx = "_esp" if esp else ""
open(out + "/old%s.bin" % sfx, "wb").write(old)
open(out + "/new%s.bin" % sfx, "wb").write(new)
print("old %d bytes, new %d bytes" % (len(old), len(new)))
