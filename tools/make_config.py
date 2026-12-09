#!/usr/bin/env python3
"""Build config/game.toml for Prince of Persia: The Sands of Time (XDK 5558).

Sources, lowest to highest priority:
  analysis/game_5558.toml     xbe_symbols with the SDK's 5558 signatures (the name list comes from here)
  analysis/game_try5849.toml  xbe_symbols with the 5849 signatures (PoP's non-LTCG libraries sit close to them)
  analysis/symbols.txt        XbSymbolDatabaseCLI output
  config/manual.toml          addresses proven by hand
config/hooks.toml is appended. Only addresses are written, no game bytes.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
p = lambda *a: os.path.join(ROOT, *a)

# toolkit name -> XbSymbolDatabase name, where they differ
ALIAS = {
    "D3D_pDevice": "D3D_g_pDevice",
    "D3D_RenderState": "D3D_g_RenderState",
    "D3D_DeferredTextureState": "D3D_g_DeferredTextureState",
    "D3D_Streams": "D3D_g_Stream",
    "XPP_GamepadType": "g_DeviceType_Gamepad",
    "XPP_MemoryUnitType": "g_DeviceType_MU",
    "D3D_MakeRequestedSpace": "D3D_MakeRequestedSpace_8",
    "IDirectSoundBuffer_SetMixBinVolumes": "IDirectSoundBuffer_SetMixBinVolumes_8",
    "CDirectSoundStream_SetMixBinVolumes": "CDirectSoundStream_SetMixBinVolumes_8",
    "IDirectSoundStream_SetMixBinVolumes": "IDirectSoundStream_SetMixBinVolumes_8",
}
# the XDK build whose layout.toml matches this title's libraries
LAYOUT_XDK = 5849
ENTRY = re.compile(r"^(\w+)(\s*=\s*)(0x[0-9A-Fa-f]+|\d+)(.*)$")


def read_toml_addrs(path):
    out, sec = {}, None
    if not os.path.exists(path):
        return out
    for line in open(path):
        m = re.match(r"^\[(\w+)\]", line)
        if m:
            sec = m.group(1)
            continue
        m = ENTRY.match(line.strip())
        if m and sec in ("symbols", "data"):
            out[m.group(1)] = int(m.group(3), 0)
    return out


def main():
    alt = read_toml_addrs(p("analysis", "game_try5849.toml"))
    manual = read_toml_addrs(p("config", "manual.toml"))
    xs = {}
    for line in open(p("analysis", "symbols.txt")):
        m = re.match(r"(\w+?)__(\w+) = 0x([0-9a-f]+)", line.strip())
        if m:
            xs[m.group(2)] = int(m.group(3), 16)

    out, zeros, sec, seen = [], [], None, set()
    stats = dict(sig5558=0, sig5849=0, xbsymdb=0, manual=0, zero=0)
    for line in open(p("analysis", "game_5558.toml")).read().splitlines():
        m = re.match(r"^\[(\w+)\]", line)
        if m:
            sec = m.group(1)
        m = ENTRY.match(line)
        if m and sec in ("symbols", "data"):
            name, eq, val, rest = m.groups()
            seen.add(name)
            a, b, x = int(val, 0), alt.get(name, 0), xs.get(ALIAS.get(name, name))
            cands = {k: v for k, v in (("sig5558", a), ("sig5849", b), ("xbsymdb", x)) if v}
            if len(set(cands.values())) > 1:
                print("disagree %-44s %s" % (name, "  ".join(f"{k}={v:#x}" for k, v in cands.items())))
            if name in manual:
                new, src = manual[name], "manual"
            elif x:
                new, src = x, "xbsymdb"
            elif b:
                new, src = b, "sig5849"
            else:
                new, src = a, "sig5558"
            if new:
                stats[src] += 1
                line = f"{name}{eq}0x{new:06X}{rest}  # {src}"
            else:
                stats["zero"] += 1
                zeros.append(name)
                line = f"{name}{eq}0{rest}"
        if sec == "xbe" and re.match(r"^xdk\s*=", line):
            line = "xdk = %d  # layout build, see config/manual.toml" % LAYOUT_XDK
        out.append(line)

    # manual names the list lacks go at the end of their section
    cur, extra = None, {}
    if os.path.exists(p("config", "manual.toml")):
        for line in open(p("config", "manual.toml")):
            m = re.match(r"^\[(\w+)\]", line)
            if m:
                cur = m.group(1)
                continue
            m = ENTRY.match(line.strip())
            if m and cur and m.group(1) not in seen:
                extra.setdefault(cur, []).append(f"{m.group(1):<52} = 0x{int(m.group(3), 0):06X}  # manual (added)")
    for secname, new in extra.items():
        idx = max((k for k, l in enumerate(out) if l.strip() == f"[{secname}]"), default=None)
        if idx is None:
            out += ["", f"[{secname}]"] + new
            continue
        end = idx + 1
        while end < len(out) and not out[end].startswith("["):
            end += 1
        while end > idx + 1 and not out[end - 1].strip():
            end -= 1
        out[end:end] = new
        stats["manual"] += len(new)

    text = "\n".join(out) + "\n"
    if os.path.exists(p("config", "hooks.toml")):
        text += "\n" + open(p("config", "hooks.toml")).read()
    open(p("config", "game.toml"), "w", newline="\n").write(text)
    print(stats)
    print("still 0:", " ".join(zeros))


if __name__ == "__main__":
    sys.exit(main())
