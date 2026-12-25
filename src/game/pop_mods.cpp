// Scripts changed by a mod. The game holds nearly all of its scripts twice: as code for its interpreter, in the archive,
// and built into the program (a table of script and function at 43B178). It loads a script the program has without the
// archive's code, so a mod's version would never run. Here a script a running mod replaces gets its code back as it is
// loaded and loses the built-in function: the game then interprets it, as it does by itself for a script it has no
// function for. The procedures a script calls (code of other scripts) are built in the same way, and the game's table of
// them is empty, so the script brings its own copies.
#include <cstdint>
#include <cstring>
#include <map>
#include <utility>

#include "common/mods.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

using kernel::R32;
using kernel::W32;

X86_EXTERN_FUNC(__imp__sub_000F94C0);
X86_EXTERN_FUNC(__imp__sub_000F8FB0);
X86_EXTERN_FUNC(sub_000955C0);
X86_EXTERN_FUNC(sub_00016060);

namespace {
// a script: +0 its code, +4 the size of its variables, +8 its texts, +C uses (16 bits), +10 the built-in function
constexpr uint32_t kCode = 0, kBuiltIn = 0x10;
// a procedure: +0 its place in the table, +4 its number, +10 its code, +5C the built-in function
constexpr uint32_t kProcedures = 0x66f730, kProcedureSize = 100;
constexpr uint32_t kFirstPlace = 0x400, kPlaces = 0x1000;  // of the table; the game counts its own from 0, and has none
constexpr uint8_t kCall = 0x1b, kCodeEnd = 0x1f;           // kinds of instruction (the last byte of one)
constexpr uint16_t kText = 0x26;                           // the number of one that is a text: its value is the place in them

std::map<std::pair<uint32_t, uint32_t>, uint32_t> g_places;     // script and procedure: its place in the table
struct Unlinked { uint32_t procs; uint64_t first; };
std::map<uint32_t, Unlinked> g_unlinked;  // by the script's code

uint32_t Room(X86Context& __restrict ctx, uint8_t* base, uint32_t size) {  // from the game's memory manager
    const auto saved = ctx;
    if (!R32(0x46b1a4)) { X86_PUSH32(0u); sub_000955C0(ctx, base); ctx = saved; }
    ctx.ecx = R32(0x46b1a4);
    ctx.edx = size;
    X86_PUSH32(0u);
    sub_00016060(ctx, base);
    const uint32_t at = ctx.eax;
    ctx = saved;
    return at;
}
}  // namespace

// the loader of a script, by its key
X86_FUNC(sub_000F94C0) {
    const uint32_t key = R32(ctx.esp + 4);
    __imp__sub_000F94C0(ctx, base);
    const uint32_t script = ctx.eax;
    const mods::Script* mod = mods::ScriptOf(key);
    if (!mod || !script || R32(script + kCode) || !R32(script + kBuiltIn)) return;
    if (mod->missing) {
        LOGR("mods: script %08X calls procedure %X, which the archive doesn't have; the game's own script is used", key, mod->missing);
        return;
    }
    for (const mods::Procedure& p : mod->procedures)
        if (!g_places.contains({key, p.id})) {
            const uint32_t place = kFirstPlace + uint32_t(g_places.size());
            if (place >= kPlaces) { LOGR("mods: no room for script %08X; the game's own is used", key); return; }
            g_places[{key, p.id}] = place;
        }
    // one block, freed with the script's code: the code, the procedures' and its end, the procedures, their texts
    const uint32_t size = uint32_t(mod->code.size()), procs = uint32_t(mod->procs.size()) + 8, count = uint32_t(mod->procedures.size());
    const uint32_t code = Room(ctx, base, size + procs + count * kProcedureSize + uint32_t(mod->texts.size()));
    if (!code) return;
    const uint32_t body = code + size, table = body + procs, texts = table + count * kProcedureSize;
    std::memcpy(kernel::HostPtr(code), mod->code.data(), size);
    std::memset(kernel::HostPtr(body), 0, procs + count * kProcedureSize);
    if (!mod->procs.empty()) std::memcpy(kernel::HostPtr(body), mod->procs.data(), mod->procs.size());
    if (!mod->texts.empty()) std::memcpy(kernel::HostPtr(texts), mod->texts.data(), mod->texts.size());
    W32(table - 4, uint32_t(kCodeEnd) << 24);
    auto calls = [&](uint32_t at, uint32_t bytes) {
        for (uint32_t i = at; i < at + bytes; i += 8)
            if (const uint32_t v = R32(i + 4); v >> 24 == kCall) W32(i + 4, (v & 0xffff0000u) | g_places.at({key, v & 0xffff}));
    };
    calls(code, size);
    for (uint32_t i = 0; i < count; i++) {
        const mods::Procedure& p = mod->procedures[i];
        const uint32_t place = g_places.at({key, p.id}), at = table + i * kProcedureSize;
        W32(at, place);
        W32(at + 4, p.id);
        W32(at + 0x10, body + p.at);
        calls(body + p.at, p.size);
        for (uint32_t t = body + p.at; t < body + p.at + p.size; t += 8)
            if (const uint32_t v = R32(t + 4); v >> 24 == 1 && uint16_t(v) == kText) W32(t, R32(t) + texts + p.text);
        W32(kProcedures + place * 4, at);
    }
    uint64_t first;
    std::memcpy(&first, kernel::HostPtr(body), 8);
    if (count) g_unlinked[code] = {body, first};
    W32(script + kCode, code);
    W32(script + kBuiltIn, 0);
    LOGR("mods: script %08X runs the mod's version, %u instructions and %u procedures", key, size / 8, count);
}

// the linker of a script's code (eax): numbers become places in the interpreter's tables, keys become objects
X86_FUNC(sub_000F8FB0) {
    const uint32_t code = ctx.eax;
    __imp__sub_000F8FB0(ctx, base);
    auto u = g_unlinked.find(code);
    if (u == g_unlinked.end()) return;
    const Unlinked its = u->second;
    g_unlinked.erase(u);
    uint64_t first;
    std::memcpy(&first, kernel::HostPtr(its.procs), 8);
    if (first != its.first) return;  // the script was freed before it was linked, and this is another's code
    const auto saved = ctx;
    ctx.eax = its.procs;
    ctx.edi = 0;  // no script: their texts are in place
    X86_PUSH32(0u);
    X86_PUSH32(0u);
    __imp__sub_000F8FB0(ctx, base);
    ctx = saved;
}
