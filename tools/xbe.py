"""Small XBE helpers for analysis: load, address mapping, disassembly, operand cross references.

  xbe.py dis <va> [count]          linear disassembly
  xbe.py refs <va> [section]       instructions whose displacement or immediate is <va>
  xbe.py bytes <va> [count]        hex dump
"""
import struct
import sys

from capstone import Cs, CS_ARCH_X86, CS_MODE_32


class XBE:
    def __init__(self, path="assets/default.xbe"):
        self.d = d = open(path, "rb").read()
        self.base, = struct.unpack_from("<I", d, 0x104)
        n, addr = struct.unpack_from("<II", d, 0x11C)
        self.sections = []
        for i in range(n):
            o = addr - self.base + i * 0x38
            flags, va, vs, ra, rs, name_addr = struct.unpack_from("<6I", d, o)
            no = name_addr - self.base
            self.sections.append((d[no:d.index(b"\0", no)].decode("latin-1"), va, vs, ra, rs, flags))

    def off(self, va):
        for name, sva, vs, ra, rs, flags in self.sections:
            if sva <= va < sva + rs:
                return ra + va - sva
        raise ValueError(f"{va:#x} not in a section's file data")

    def section(self, name):
        return next(s for s in self.sections if s[0] == name)

    def read(self, va, n):
        o = self.off(va)
        return self.d[o:o + n]

    def u32(self, va):
        return struct.unpack("<I", self.read(va, 4))[0]

    def dis(self, va, count=20):
        md = Cs(CS_ARCH_X86, CS_MODE_32)
        out = []
        for i, ins in enumerate(md.disasm(self.read(va, count * 15), va)):
            if i >= count:
                break
            out.append(ins)
        return out

    def refs(self, target, only=None):
        """Addresses of 4-byte little endian occurrences of target in code sections (operand candidates)."""
        pat = struct.pack("<I", target)
        hits = []
        for name, sva, vs, ra, rs, flags in self.sections:
            if only and name != only:
                continue
            if not flags & 4:
                continue
            blob = self.d[ra:ra + rs]
            i = blob.find(pat)
            while i >= 0:
                hits.append((name, sva + i))
                i = blob.find(pat, i + 1)
        return hits


def main():
    x = XBE()
    cmd, va = sys.argv[1], int(sys.argv[2], 16)
    if cmd == "dis":
        for ins in x.dis(va, int(sys.argv[3]) if len(sys.argv) > 3 else 20):
            print(f"  {ins.address:08x}  {ins.bytes.hex():<22} {ins.mnemonic} {ins.op_str}")
    elif cmd == "refs":
        for name, a in x.refs(va, sys.argv[3] if len(sys.argv) > 3 else None):
            print(f"  {name:<8} {a:08x}")
    elif cmd == "bytes":
        n = int(sys.argv[3]) if len(sys.argv) > 3 else 64
        b = x.read(va, n)
        for i in range(0, len(b), 16):
            print(f"  {va + i:08x}  {b[i:i + 16].hex(' ')}")


if __name__ == "__main__":
    main()
