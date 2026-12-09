"""Print an XBE's header, certificate, sections, library versions and kernel imports."""
import hashlib
import struct
import sys

ENTRY_KEYS = {"retail": 0xA8FC57AB, "debug": 0x94859D4B}
THUNK_KEYS = {"retail": 0x5B6D40B6, "debug": 0xEFB1F152}


def main(path):
    data = open(path, "rb").read()
    assert data[:4] == b"XBEH", "not an XBE"
    (base, hdr_size, image_size, img_hdr_size, timestamp, cert_addr, n_sections, sections_addr,
     init_flags, entry, tls_addr) = struct.unpack_from("<11I", data, 0x104)
    (thunk,) = struct.unpack_from("<I", data, 0x158)
    n_libs, libs_addr, kernel_lib, xapi_lib = struct.unpack_from("<4I", data, 0x160)
    print(f"file      {path}")
    print(f"sha256    {hashlib.sha256(data).hexdigest()}")
    print(f"size      {len(data)}  base 0x{base:08X}  image 0x{image_size:X}  timestamp 0x{timestamp:08X}")
    for kind in ENTRY_KEYS:
        e, t = entry ^ ENTRY_KEYS[kind], thunk ^ THUNK_KEYS[kind]
        if base <= e < base + image_size and base <= t < base + image_size:
            print(f"kind      {kind}  entry 0x{e:08X}  kernel thunk 0x{t:08X}  tls 0x{tls_addr:08X}")
            thunk_va = t

    c = cert_addr - base
    title_id, = struct.unpack_from("<I", data, c + 8)
    title = data[c + 0xC:c + 0xC + 80].decode("utf-16-le").rstrip("\0")
    region, = struct.unpack_from("<I", data, c + 0xA0)
    print(f"title     {title!r}  id 0x{title_id:08X}  region 0x{region:X}")

    print("\nsections  name          flags      vaddr      vsize      raw        rawsize")
    secs = []
    for i in range(n_sections):
        o = sections_addr - base + i * 0x38
        flags, va, vs, ra, rs, name_addr = struct.unpack_from("<6I", data, o)
        n = name_addr - base
        name = data[n:data.index(b"\0", n)].decode("latin-1")
        secs.append((name, flags, va, vs, ra, rs))
        f = "".join(ch for bit, ch in ((1, "W"), (2, "P"), (4, "X"), (8, "I")) if flags & bit)
        print(f"          {name:<13} {f:<10} 0x{va:08X} 0x{vs:08X} 0x{ra:08X} 0x{rs:08X}")

    print("\nlibraries")
    for i in range(n_libs):
        o = libs_addr - base + i * 16
        name = data[o:o + 8].rstrip(b"\0").decode("latin-1")
        major, minor, build, flags = struct.unpack_from("<4H", data, o + 8)
        qfe = flags & 0x1FFF
        approved = (flags >> 13) & 3
        print(f"          {name:<9} {major}.{minor}.{build}.{qfe}  approved={approved}  debug={flags >> 15}")

    # kernel thunk table: ordinals | 0x80000000, zero terminated
    def off(va):
        for name, flags, sva, vs, ra, rs in secs:
            if sva <= va < sva + rs:
                return ra + va - sva
        raise ValueError(hex(va))
    o = off(thunk_va)
    ords = []
    while True:
        (v,) = struct.unpack_from("<I", data, o)
        if not v:
            break
        ords.append(v & 0x7FFFFFFF)
        o += 4
    print(f"\nkernel imports ({len(ords)}): {sorted(ords)}")


if __name__ == "__main__":
    for p in sys.argv[1:]:
        main(p)
        print()
