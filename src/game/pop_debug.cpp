// Bring-up tools, off unless their environment variable is set.
// POPSOT_SCAN=<text>[,<text>...] and POPSOT_SCAN_AT=<seconds>: the guest addresses holding each text (ASCII, any case,
// and UTF-16), once, that long after the first frame.
#define NOMINMAX
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "core/input.h"
#include "core/log.h"
#include "gpu/backend.h"
#include "gpu/texture.h"
#include "kernel/kernel.h"
#include "xdk/d3d8.h"

#ifdef _WIN32
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#endif

namespace pop {
#ifdef _WIN32  // the memory traps and the callers' names use Windows' own debugging calls
// POPSOT_TRAP=<text, '.' for a NUL>: which recompiled functions read that text. Its pages are made unreadable; each
// fault is noted, the page opened for one instruction, then closed again. Names are logged POPSOT_TRAP_FOR seconds on.
namespace {
struct Hit { void* rip; uint32_t va; uint32_t n; };
Hit g_hits[512];
volatile long g_hit_count = 0;
uint32_t g_trap_page[8], g_trap_at[8];
int g_trap_pages = 0;
bool g_trap_on = false;
std::chrono::steady_clock::time_point g_trap_since;

void TrapProtect(bool closed) {
    DWORD old;
    for (int i = 0; i < g_trap_pages; i++)
        VirtualProtect(::kernel::g_base + g_trap_page[i], 0x1000, closed ? PAGE_NOACCESS : PAGE_READWRITE, &old);
}

LONG CALLBACK TrapHandler(EXCEPTION_POINTERS* e) {
    if (!g_trap_on) return EXCEPTION_CONTINUE_SEARCH;
    DWORD code = e->ExceptionRecord->ExceptionCode;
    if (code == EXCEPTION_ACCESS_VIOLATION) {
        uint64_t off = e->ExceptionRecord->ExceptionInformation[1] - uint64_t(::kernel::g_base);
        bool ours = false;
        for (int i = 0; i < g_trap_pages; i++) ours |= (off & ~0xFFFull) == g_trap_page[i];
        if (!ours) return EXCEPTION_CONTINUE_SEARCH;
        for (int i = 0; i < g_trap_pages; i++) {
            if (off + 0x30 < g_trap_at[i] || off > g_trap_at[i] + 0x40) continue;
            void* rip = e->ExceptionRecord->ExceptionAddress;
            long n = g_hit_count;
            bool seen = false;
            for (long k = 0; k < n; k++)
                if (g_hits[k].rip == rip) { g_hits[k].n++; seen = true; break; }
            if (!seen && n < 512) { g_hits[n] = {rip, uint32_t(off), 1}; g_hit_count = n + 1; }
            break;
        }
        TrapProtect(false);
        e->ContextRecord->EFlags |= 0x100;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (code == EXCEPTION_SINGLE_STEP) {
        TrapProtect(true);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void TrapReport() {
    g_trap_on = false;
    TrapProtect(false);
    HANDLE proc = GetCurrentProcess();
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(proc, nullptr, TRUE);
    for (long k = 0; k < g_hit_count; k++) {
        char buf[sizeof(SYMBOL_INFO) + 256] = {};
        SYMBOL_INFO* si = reinterpret_cast<SYMBOL_INFO*>(buf);
        si->SizeOfStruct = sizeof(SYMBOL_INFO);
        si->MaxNameLen = 255;
        DWORD64 disp = 0;
        bool ok = SymFromAddr(proc, DWORD64(g_hits[k].rip), &disp, si);
        LOGR("trap: %s+%llX read %08X x%u", ok ? si->Name : "?", (unsigned long long)disp, g_hits[k].va, g_hits[k].n);
    }
    LOGR("trap: done, %ld places", g_hit_count);
    logx::Flush();
}

void TrapStart() {
    const char* t = std::getenv("POPSOT_TRAP");
    if (!t) return;
    std::string pat = t;
    for (char& c : pat) if (c == '.') c = 0;
    const uint8_t* base = ::kernel::g_base;
    for (uint64_t va = 0x800000; va < 0x10000000ull && g_trap_pages < 8;) {
        MEMORY_BASIC_INFORMATION mi{};
        if (!VirtualQuery(base + va, &mi, sizeof mi)) break;
        uint64_t start = uint64_t(static_cast<const uint8_t*>(mi.BaseAddress) - base);
        uint64_t end = std::min<uint64_t>(start + mi.RegionSize, 0x10000000ull);
        if (mi.State == MEM_COMMIT && mi.Protect == PAGE_READWRITE)
            for (uint64_t a = va; a + pat.size() < end && g_trap_pages < 8; a++)
                if (!std::memcmp(base + a, pat.data(), pat.size())) {
                    g_trap_page[g_trap_pages] = uint32_t(a) & ~0xFFFu;
                    g_trap_at[g_trap_pages++] = uint32_t(a);
                    LOGR("trap: watching %08X", uint32_t(a));
                }
        va = std::max(end, va + 0x1000);
    }
    AddVectoredExceptionHandler(1, TrapHandler);
    g_trap_since = std::chrono::steady_clock::now();
    g_trap_on = true;
    TrapProtect(true);
}
// POPSOT_WTRAP=<hex guest address>:<hex length> and POPSOT_WTRAP_AT=<seconds>: which code writes those bytes of
// physical memory from then on. Both views of the pages are made read only; each write fault is noted with the calls
// above it, the page opened for one instruction, then closed again. Logged POPSOT_TRAP_FOR seconds on.
struct WHit { void* rip; uint32_t va; uint32_t n; void* stack[6]; };
WHit g_whits[256];
volatile long g_whit_count = 0;
uint32_t g_wtrap_lo = 0, g_wtrap_hi = 0;
bool g_wtrap_on = false;

void WProtect(bool closed) {
    DWORD old;
    for (uint32_t view : {0x80000000u, 0xF0000000u})
        for (uint32_t p = g_wtrap_lo & ~0xFFFu; p < g_wtrap_hi; p += 0x1000)
            VirtualProtect(::kernel::g_base + (view | p), 0x1000, closed ? PAGE_READONLY : PAGE_READWRITE, &old);
}

LONG CALLBACK WTrapHandler(EXCEPTION_POINTERS* e) {
    if (!g_wtrap_on) return EXCEPTION_CONTINUE_SEARCH;
    DWORD code = e->ExceptionRecord->ExceptionCode;
    if (code == EXCEPTION_ACCESS_VIOLATION) {
        uint64_t off = e->ExceptionRecord->ExceptionInformation[1] - uint64_t(::kernel::g_base);
        if (off >> 32) return EXCEPTION_CONTINUE_SEARCH;
        uint32_t phys = uint32_t(off) & 0x0FFFFFFFu, top = uint32_t(off) >> 28;
        if ((top != 8 && top != 0xF) || phys < (g_wtrap_lo & ~0xFFFu) || phys >= ((g_wtrap_hi + 0xFFFu) & ~0xFFFu))
            return EXCEPTION_CONTINUE_SEARCH;
        if (phys + 16 > g_wtrap_lo && phys < g_wtrap_hi) {
            void* rip = e->ExceptionRecord->ExceptionAddress;
            long n = g_whit_count;
            bool seen = false;
            for (long k = 0; k < n; k++)
                if (g_whits[k].rip == rip) { g_whits[k].n++; seen = true; break; }
            if (!seen && n < 256) {
                WHit h{rip, uint32_t(off), 1, {}};
                CONTEXT c = *e->ContextRecord;
                for (int i = 0; i < 6; i++) {
                    DWORD64 image = 0;
                    PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(c.Rip, &image, nullptr);
                    if (!fn) {
                        c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp);
                        c.Rsp += 8;
                    } else {
                        void* data;
                        DWORD64 frame;
                        RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, c.Rip, fn, &c, &data, &frame, nullptr);
                    }
                    if (!c.Rip) break;
                    h.stack[i] = reinterpret_cast<void*>(c.Rip);
                }
                g_whits[n] = h;
                g_whit_count = n + 1;
            }
        }
        WProtect(false);
        e->ContextRecord->EFlags |= 0x100;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (code == EXCEPTION_SINGLE_STEP) {
        WProtect(true);
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void WTrapTick() {
    static const char* w = std::getenv("POPSOT_WTRAP");
    if (!w) return;
    using clock = std::chrono::steady_clock;
    static const clock::time_point first = clock::now();
    static const float at = std::getenv("POPSOT_WTRAP_AT") ? float(std::atof(std::getenv("POPSOT_WTRAP_AT"))) : 1.0f;
    static const float len = std::getenv("POPSOT_TRAP_FOR") ? float(std::atof(std::getenv("POPSOT_TRAP_FOR"))) : 4.0f;
    static int state = 0;
    float t = std::chrono::duration<float>(clock::now() - first).count();
    if (state == 0 && t >= at) {
        char* e;
        g_wtrap_lo = uint32_t(std::strtoul(w, &e, 16)) & 0x0FFFFFFFu;
        g_wtrap_hi = g_wtrap_lo + (*e == ':' ? uint32_t(std::strtoul(e + 1, nullptr, 16)) : 4u);
        AddVectoredExceptionHandler(1, WTrapHandler);
        LOGR("wtrap: watching %08X..%08X, now %08X %08X %08X", g_wtrap_lo, g_wtrap_hi,
             ::kernel::R32(0x80000000u | g_wtrap_lo), ::kernel::R32((0x80000000u | g_wtrap_lo) + 4),
             ::kernel::R32((0x80000000u | g_wtrap_lo) + 12));
        g_wtrap_on = true;
        WProtect(true);
        state = 1;
    } else if (state == 1 && t >= at + len) {
        g_wtrap_on = false;
        WProtect(false);
        state = 2;
        HANDLE proc = GetCurrentProcess();
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        SymInitialize(proc, nullptr, TRUE);
        auto name = [&](void* at_rip) {
            char buf[sizeof(SYMBOL_INFO) + 256] = {};
            SYMBOL_INFO* si = reinterpret_cast<SYMBOL_INFO*>(buf);
            si->SizeOfStruct = sizeof(SYMBOL_INFO);
            si->MaxNameLen = 255;
            DWORD64 disp = 0;
            return SymFromAddr(proc, DWORD64(at_rip), &disp, si) ? std::string(si->Name) : std::string("?");
        };
        for (long k = 0; k < g_whit_count; k++) {
            std::string line = name(g_whits[k].rip);
            for (void* s : g_whits[k].stack)
                if (s) line += " < " + name(s);
            LOGR("wtrap: %08X x%u %s", g_whits[k].va, g_whits[k].n, line.c_str());
        }
        LOGR("wtrap: done, %ld places, now %08X %08X", g_whit_count, ::kernel::R32(0x80000000u | g_wtrap_lo),
             ::kernel::R32((0x80000000u | g_wtrap_lo) + 12));
        logx::Flush();
    }
}
}  // namespace
#endif

// POPSOT_PAD="3:start 9:a 9.5:down ...": controller presses at those seconds after the first poll, each held a moment
// (up down left right start back a b x y), with or without the window in front: test runs that leave the keyboard
// and the screen alone. POPSOT_SHOT="12,15": the runtime's own screenshot of the picture at those seconds.
void DebugPad(int port, input::Pad& pad) {
    static const char* spec = std::getenv("POPSOT_PAD");
    if (!spec || port != 0) return;
    using clock = std::chrono::steady_clock;
    static const clock::time_point first = clock::now();
    // also the sticks, "20:lup:4" (left stick up for 4 seconds; lup ldown lleft lright rup rdown rleft rright), and
    // any press may give its own length that way
    struct Press { float at, len; uint16_t buttons; int analog; int stick; };
    static const std::vector<Press> presses = [] {
        std::vector<Press> v;
        static const char* const names[] = {"up", "down", "left", "right", "start", "back", "", "", "a", "b", "x", "y",
                                            "lup", "ldown", "lleft", "lright", "rup", "rdown", "rleft", "rright"};
        for (const char* p = spec; *p;) {
            char* e;
            float at = std::strtof(p, &e);
            if (*e != ':') break;
            const char* n = e + 1;
            size_t len = std::strcspn(n, " :");
            float held = n[len] == ':' ? std::strtof(n + len + 1, nullptr) : 0.15f;
            for (int i = 0; i < 20; i++)
                if (*names[i] && std::strlen(names[i]) == len && !std::strncmp(n, names[i], len))
                    v.push_back({at, held, uint16_t(i < 8 ? 1u << i : 0), i >= 8 && i < 12 ? i - 8 : -1, i >= 12 ? i - 12 : -1});
            p = n + std::strcspn(n, " ");
            while (*p == ' ') p++;
        }
        return v;
    }();
    float t = std::chrono::duration<float>(clock::now() - first).count();
    pad.connected = true;
    for (const Press& p : presses)
        if (t >= p.at && t < p.at + p.len) {
            pad.buttons |= p.buttons;
            if (p.analog >= 0) pad.analog[p.analog] = 255;
            if (p.stick >= 0) {
                int16_t& axis = p.stick < 4 ? (p.stick < 2 ? pad.ly : pad.lx) : (p.stick < 6 ? pad.ry : pad.rx);
                axis = (p.stick & 3) == 0 || (p.stick & 3) == 3 ? 32767 : -32767;
            }
        }
}

// POPSOT_DRAWS=<seconds>: one frame's draws that long after the first frame, runs of like draws on one line each:
// the target and its size, the viewport, the first texture and its size, and the blend
static int g_draws_state = 0;  // 0 waiting, 1 logging, 2 done
static std::string Callers();
static void LogDraw(const gpu::State& s) {
    if (g_draws_state != 1) return;
    static uint32_t last[12], run = 0;
    uint32_t w = 0, h = 0;
    gpu::SurfaceSize(s.rt, w, h);
    gpu::TextureDesc td{};
    bool tex = s.textures[0] && gpu::Describe(s.textures[0], td);
    uint32_t now[12] = {s.rt.data, w, h, uint32_t(s.viewport.w), uint32_t(s.viewport.h), tex ? td.data : 0, tex ? td.width : 0,
                        tex ? td.height : 0, s.simple[0x304 / 4], s.simple[0x344 / 4], s.simple[0x348 / 4], s.vs_handle & 1};
    // POPSOT_DRAWS_WHO: each draw with the depth test off (the 2D) also with the functions that called it
    static const bool who = std::getenv("POPSOT_DRAWS_WHO") != nullptr;
    if (who && w == 640 && !s.rs[gpu::kRsZEnable])
        LOGR("draws: 2D tex0 %08X %ux%u blend %u src %X dst %X op %X: %s", now[5], now[6], now[7], now[8], now[9], now[10],
             s.simple[0x350 / 4], Callers().c_str());
    if (!std::memcmp(now, last, sizeof(now))) { run++; return; }
    if (run) LOGR("draws:   (and %u more like it)", run);
    run = 0;
    std::memcpy(last, now, sizeof(now));
    LOGR("draws: target %08X %ux%u viewport %ux%u | tex0 %08X %ux%u | blend %u src %X dst %X | program %u", now[0], w, h,
         now[3], now[4], now[5], now[6], now[7], now[8], now[9], now[10], now[11]);
}

// POPSOT_WHO=<hex address of a texture's pixels> and POPSOT_WHO_AT=<seconds>: for one frame, each draw with that
// first texture: its vertex shader, the first two stages' states as the title's memory has them, and who called it
static int g_who_state = 0;
static uint32_t g_who_tex = 0;
// the functions on the way to here, the nearest first
static std::string Callers() {
    std::string line;
#ifdef _WIN32
    void* stack[24] = {};
    USHORT n = RtlCaptureStackBackTrace(1, 24, stack, nullptr);
    static bool sym = false;
    HANDLE proc = GetCurrentProcess();
    if (!sym) {
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        SymInitialize(proc, nullptr, TRUE);
        sym = true;
    }
    for (USHORT i = 0; i < n; i++) {
        char buf[sizeof(SYMBOL_INFO) + 256] = {};
        SYMBOL_INFO* si = reinterpret_cast<SYMBOL_INFO*>(buf);
        si->SizeOfStruct = sizeof(SYMBOL_INFO);
        si->MaxNameLen = 255;
        DWORD64 disp = 0;
        line += std::string(i ? " < " : "") + (SymFromAddr(proc, DWORD64(stack[i]), &disp, si) ? si->Name : "?");
    }
#endif
    return line;
}
static void WhoDraw(const gpu::State& s) {
    if (g_who_state != 1) return;
    gpu::TextureDesc td{};
    if (!s.textures[0] || !gpu::Describe(s.textures[0], td) || td.data != g_who_tex) return;
    const std::string line = Callers();
    std::string t0, t1;
    char num[16];
    for (int i = 0; i < 32; i++) {
        snprintf(num, sizeof(num), " %X", s.tss[0][size_t(i)]);
        t0 += num;
        snprintf(num, sizeof(num), " %X", s.tss[1][size_t(i)]);
        t1 += num;
    }
    LOGR("who: vs %08X tex1 %08X | tss0%s | tss1%s | %s", s.vs_handle, s.textures[1], t0.c_str(), t1.c_str(), line.c_str());
}

void DebugFrame() {
    if (static const char* who = std::getenv("POPSOT_WHO"); who) {
        static const std::chrono::steady_clock::time_point first = std::chrono::steady_clock::now();
        static const float at = std::getenv("POPSOT_WHO_AT") ? float(std::atof(std::getenv("POPSOT_WHO_AT"))) : 10.0f;
        if (g_who_state == 1) {
            g_who_state = 2;
            LOGR("who: end of the frame");
            logx::Flush();
        } else if (g_who_state == 0 && std::chrono::duration<float>(std::chrono::steady_clock::now() - first).count() >= at) {
            g_who_tex = uint32_t(std::strtoul(who, nullptr, 16));
            g_who_state = 1;
            d3d::g_guest_draw = WhoDraw;
        }
    }
    if (static const char* at = std::getenv("POPSOT_DRAWS"); at) {
        static const std::chrono::steady_clock::time_point first = std::chrono::steady_clock::now();
        if (g_draws_state == 1) {
            g_draws_state = 2;
            LOGR("draws: end of the frame");
        } else if (g_draws_state == 0 &&
                   std::chrono::duration<float>(std::chrono::steady_clock::now() - first).count() >= std::strtof(at, nullptr)) {
            g_draws_state = 1;
            d3d::g_guest_draw = LogDraw;
            LOGR("draws: one frame");
        }
    }
    static const char* shots = std::getenv("POPSOT_SHOT");
    if (shots) {
        static const std::chrono::steady_clock::time_point first = std::chrono::steady_clock::now();
        static const char* next = shots;
        if (*next && std::chrono::duration<float>(std::chrono::steady_clock::now() - first).count() >= std::strtof(next, nullptr)) {
            gpu::g_screenshot = true;
            next += std::strcspn(next, ",");
            if (*next) next++;
        }
    }
#ifdef _WIN32  // (to the end: the traps and the memory scan)
    if (g_trap_on && std::chrono::steady_clock::now() - g_trap_since >
                         std::chrono::seconds(std::getenv("POPSOT_TRAP_FOR") ? std::atoi(std::getenv("POPSOT_TRAP_FOR")) : 4))
        TrapReport();
    WTrapTick();
    static const char* want = std::getenv("POPSOT_SCAN");
    if (!want) return;
    using clock = std::chrono::steady_clock;
    static const clock::time_point first = clock::now();
    static const float at = std::getenv("POPSOT_SCAN_AT") ? float(std::atof(std::getenv("POPSOT_SCAN_AT"))) : 15.0f;
    static bool done = false;
    if (done || std::chrono::duration<float>(clock::now() - first).count() < at) return;
    done = true;
    std::vector<std::string> texts;
    for (const char* p = want; *p;) {
        const char* e = std::strchr(p, ',');
        texts.emplace_back(p, e ? size_t(e - p) : std::strlen(p));
        p = e ? e + 1 : p + texts.back().size();
    }
    auto lower = [](uint8_t c) { return c >= 'A' && c <= 'Z' ? uint8_t(c + 32) : c; };
    const uint8_t* base = ::kernel::g_base;
    for (uint64_t va = 0x10000; va < 0x100000000ull;) {
        MEMORY_BASIC_INFORMATION mi{};
        if (!VirtualQuery(base + va, &mi, sizeof mi)) break;
        uint64_t start = uint64_t(static_cast<const uint8_t*>(mi.BaseAddress) - base);
        uint64_t end = std::min<uint64_t>(start + mi.RegionSize, 0x100000000ull);
        bool readable = mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && mi.Protect;
        if (readable) {
            for (const std::string& t : texts) {
                size_t n = t.size();
                int hits = 0;
                for (uint64_t a = std::max<uint64_t>(va, start); a + n * 2 < end && hits < 40; a++) {
                    const uint8_t* p = base + a;
                    if (lower(p[0]) != lower(uint8_t(t[0]))) continue;
                    bool ascii = true, wide = true;
                    for (size_t i = 0; i < n && (ascii || wide); i++) {
                        if (lower(p[i]) != lower(uint8_t(t[i]))) ascii = false;
                        if (lower(p[i * 2]) != lower(uint8_t(t[i])) || p[i * 2 + 1]) wide = false;
                    }
                    if (!ascii && !wide) continue;
                    hits++;
                    char ctx[97] = {};
                    for (int i = 0; i < 96; i++) {
                        uint8_t c = a >= 32 + start ? p[i - 32] : uint8_t('.');
                        ctx[i] = c >= 32 && c < 127 ? char(c) : '.';
                    }
                    LOGR("scan: %s %s at %08X: %s", t.c_str(), ascii ? "ascii" : "utf16", uint32_t(a), ctx);
                }
            }
        }
        va = std::max(end, va + 0x1000);
    }
    // POPSOT_DUMP=<hex address>:<hex length>[,...]: those bytes into dump_<address>.bin beside the log's folder
    // POPSOT_DUMP=all: every committed region below 256 MB into mem.bin as (address, length, bytes) records
    const char* d = std::getenv("POPSOT_DUMP");
    if (d && !std::strcmp(d, "all")) {
        std::string name = std::string(std::getenv("POPSOT_DUMP_DIR") ? std::getenv("POPSOT_DUMP_DIR") : ".") + "\\mem.bin";
        if (FILE* f = std::fopen(name.c_str(), "wb")) {
            for (uint64_t va = 0x10000; va < 0x10000000ull;) {
                MEMORY_BASIC_INFORMATION mi{};
                if (!VirtualQuery(base + va, &mi, sizeof mi)) break;
                uint64_t start = uint64_t(static_cast<const uint8_t*>(mi.BaseAddress) - base);
                uint64_t end = std::min<uint64_t>(start + mi.RegionSize, 0x10000000ull);
                if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && mi.Protect) {
                    uint32_t rec[2] = {uint32_t(va), uint32_t(end - va)};
                    std::fwrite(rec, 4, 2, f);
                    std::fwrite(base + va, 1, rec[1], f);
                }
                va = std::max(end, va + 0x1000);
            }
            std::fclose(f);
            LOGR("scan: memory written to %s", name.c_str());
        }
    } else if (d) {
        for (const char* p = d; *p;) {
            char* e = nullptr;
            uint32_t a = uint32_t(std::strtoul(p, &e, 16));
            uint32_t n = *e == ':' ? uint32_t(std::strtoul(e + 1, &e, 16)) : 0x1000;
            std::string name = std::string(std::getenv("POPSOT_DUMP_DIR") ? std::getenv("POPSOT_DUMP_DIR") : ".") + "\\dump_" + std::to_string(a) + ".bin";
            if (FILE* f = std::fopen(name.c_str(), "wb")) {
                std::fwrite(base + a, 1, n, f);
                std::fclose(f);
                LOGR("scan: %08X +%X written to %s", a, n, name.c_str());
            }
            p = *e == ',' ? e + 1 : e;
            if (p == d) break;
        }
    }
    TrapStart();
    LOGR("scan: done");
    logx::Flush();
#endif
}
}  // namespace pop
