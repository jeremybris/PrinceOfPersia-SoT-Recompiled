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

#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")

namespace pop {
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
}  // namespace

// POPSOT_PAD="3:start 9:a 9.5:down ...": controller presses at those seconds after the first poll, each held a moment
// (up down left right start back a b x y), with or without the window in front: test runs that leave the keyboard
// and the screen alone. POPSOT_SHOT="12,15": the runtime's own screenshot of the picture at those seconds.
void DebugPad(int port, input::Pad& pad) {
    static const char* spec = std::getenv("POPSOT_PAD");
    if (!spec || port != 0) return;
    using clock = std::chrono::steady_clock;
    static const clock::time_point first = clock::now();
    struct Press { float at; uint16_t buttons; int analog; };
    static const std::vector<Press> presses = [] {
        std::vector<Press> v;
        static const char* const names[] = {"up", "down", "left", "right", "start", "back", "", "", "a", "b", "x", "y"};
        for (const char* p = spec; *p;) {
            char* e;
            float at = std::strtof(p, &e);
            if (*e != ':') break;
            const char* n = e + 1;
            size_t len = std::strcspn(n, " ");
            for (int i = 0; i < 12; i++)
                if (*names[i] && std::strlen(names[i]) == len && !std::strncmp(n, names[i], len))
                    v.push_back({at, uint16_t(i < 8 ? 1u << i : 0), i < 8 ? -1 : i - 8});
            p = n + len;
            while (*p == ' ') p++;
        }
        return v;
    }();
    float t = std::chrono::duration<float>(clock::now() - first).count();
    pad.connected = true;
    for (const Press& p : presses)
        if (t >= p.at && t < p.at + 0.15f) {
            pad.buttons |= p.buttons;
            if (p.analog >= 0) pad.analog[p.analog] = 255;
        }
}

// POPSOT_DRAWS=<seconds>: one frame's draws that long after the first frame, runs of like draws on one line each:
// the target and its size, the viewport, the first texture and its size, and the blend
static int g_draws_state = 0;  // 0 waiting, 1 logging, 2 done
static void LogDraw(const gpu::State& s) {
    if (g_draws_state != 1) return;
    static uint32_t last[12], run = 0;
    uint32_t w = 0, h = 0;
    gpu::SurfaceSize(s.rt, w, h);
    gpu::TextureDesc td{};
    bool tex = s.textures[0] && gpu::Describe(s.textures[0], td);
    uint32_t now[12] = {s.rt.data, w, h, uint32_t(s.viewport.w), uint32_t(s.viewport.h), tex ? td.data : 0, tex ? td.width : 0,
                        tex ? td.height : 0, s.simple[0x304 / 4], s.simple[0x344 / 4], s.simple[0x348 / 4], s.vs_handle & 1};
    if (!std::memcmp(now, last, sizeof(now))) { run++; return; }
    if (run) LOGR("draws:   (and %u more like it)", run);
    run = 0;
    std::memcpy(last, now, sizeof(now));
    LOGR("draws: target %08X %ux%u viewport %ux%u | tex0 %08X %ux%u | blend %u src %X dst %X | program %u", now[0], w, h,
         now[3], now[4], now[5], now[6], now[7], now[8], now[9], now[10], now[11]);
}

void DebugFrame() {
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
    if (g_trap_on && std::chrono::steady_clock::now() - g_trap_since >
                         std::chrono::seconds(std::getenv("POPSOT_TRAP_FOR") ? std::atoi(std::getenv("POPSOT_TRAP_FOR")) : 4))
        TrapReport();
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
}
}  // namespace pop