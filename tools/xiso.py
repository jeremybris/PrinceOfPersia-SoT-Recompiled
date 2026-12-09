"""List or extract files from an Xbox XISO (XDVDFS) image.

usage: xiso.py <image> list
       xiso.py <image> extract <out_dir> [name-substring ...]
"""
import os
import struct
import sys

SECTOR = 2048
MAGIC = b"MICROSOFT*XBOX*MEDIA"


def find_base(f):
    # game partition image, or a full redump with the game partition at 0x18300000
    for base in (0, 0x18300000, 0x0FD90000, 0x02080000):
        f.seek(base + 32 * SECTOR)
        if f.read(20) == MAGIC:
            return base
    raise SystemExit("not an XDVDFS image")


def walk(f, base, sector, size, prefix=""):
    if size == 0:
        return
    f.seek(base + sector * SECTOR)
    table = f.read(size)
    stack = [0]
    seen = set()
    while stack:
        off = stack.pop()
        if off in seen or off + 14 > len(table):
            continue
        seen.add(off)
        left, right, sec, sz, attr, nlen = struct.unpack_from("<HHIIBB", table, off)
        if left == 0xFFFF:
            continue
        name = table[off + 14:off + 14 + nlen].decode("latin-1")
        if left:
            stack.append(left * 4)
        if right:
            stack.append(right * 4)
        path = prefix + name
        if attr & 0x10:
            yield path + "/", sec, sz, True
            yield from walk(f, base, sec, sz, path + "/")
        else:
            yield path, sec, sz, False


def main():
    image, cmd = sys.argv[1], sys.argv[2]
    with open(image, "rb") as f:
        base = find_base(f)
        f.seek(base + 32 * SECTOR + 20)
        root_sec, root_size = struct.unpack("<II", f.read(8))
        entries = sorted(walk(f, base, root_sec, root_size))
        if cmd == "list":
            total = 0
            for path, sec, sz, is_dir in entries:
                if not is_dir:
                    total += sz
                    print(f"{sz:>12} {path}")
            print(f"{total:>12} total, base 0x{base:X}")
            return
        out, filters = sys.argv[3], [s.lower() for s in sys.argv[4:]]
        for path, sec, sz, is_dir in entries:
            if is_dir or (filters and not any(s in path.lower() for s in filters)):
                continue
            dst = os.path.join(out, path.replace("/", os.sep))
            os.makedirs(os.path.dirname(dst) or ".", exist_ok=True)
            f.seek(base + sec * SECTOR)
            with open(dst, "wb") as o:
                left = sz
                while left:
                    chunk = f.read(min(left, 1 << 24))
                    if not chunk:
                        raise SystemExit(f"short read in {path}")
                    o.write(chunk)
                    left -= len(chunk)
            print(f"{sz:>12} {path}")


if __name__ == "__main__":
    main()
