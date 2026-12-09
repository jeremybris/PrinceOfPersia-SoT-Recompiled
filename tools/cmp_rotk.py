"""Compare our config's addresses with another 5558 title's config (Athelas ROTK) to spot constant deltas.
usage: cmp_rotk.py <other game.toml> [name-prefix]"""
import re
import sys

ENTRY = re.compile(r"^(\w+)\s*=\s*(0x[0-9A-Fa-f]+|\d+)")


def read(path):
    out = {}
    for line in open(path, encoding="utf-8", errors="replace"):
        m = ENTRY.match(line.strip())
        if m:
            out.setdefault(m.group(1), int(m.group(2), 0))
    return out


ours, other = read("config/game.toml"), read(sys.argv[1])
prefix = sys.argv[2] if len(sys.argv) > 2 else ""
rows = sorted((other[n], n) for n in other if n in ours and n.startswith(prefix) and other[n] > 0x10000)
for addr, n in rows:
    o = ours[n]
    print(f"{n:<48} other {addr:#08x}  ours {o:#08x}  " + (f"delta {o - addr:#x}" if o else "MISSING"))
