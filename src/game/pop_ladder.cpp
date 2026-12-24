// Records the details when the prince stops moving on a ladder. A player saw him stuck partway through a slide once;
// it was not reproduced, so the log is to show the cause the next time. Nothing in the game is changed.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

using kernel::R32;

namespace {
float F(uint32_t at) { float v; std::memcpy(&v, ::kernel::HostPtr(at), 4); return v; }

constexpr float kStill = 1.5f;       // seconds of the game's clock without moving before it is reported
constexpr float kMoved = 0.02f;      // metres
constexpr uint32_t kReports = 20;    // a session

struct Change { float at; uint32_t action, state; float z; };
Change g_past[12];                   // the last animations and states, oldest first from g_count
uint32_t g_count = 0;
float g_from[3], g_since = 0, g_seen = -1;
bool g_told = false;
uint32_t g_reports = 0;

void Report(uint32_t obj, uint32_t vars, float now, const float* at) {
    const uint32_t anim = R32(R32(obj + 0x14)), track = anim ? R32(anim + 0x18) : 0, kit = anim ? R32(anim + 0x2c) : 0;
    const uint32_t part = anim ? R32(anim + 0x38) >> 16 & 0xff : 0;
    LOGR("ladder: the prince has not moved for %.1f s: clock %.3f step %.4f at %.3f %.3f %.3f, action %u state %X, stick %.2f direction %u, "
         "controls %X, ladder %08X height %.2f",
         now - g_since, now, F(0x470d74), at[0], at[1], at[2], R32(vars + 0xc4), R32(vars + 0x4b4), F(vars + 0xca0), R32(vars + 0x298),
         R32(vars + 0x704), R32(vars + 0x3c), F(vars + 0x148));
    if (anim)
        LOGR("ladder:   animation: pending %08X, current %08X, target %08X, part %u flags %02X, track %08X %08X %08X %08X",
             R32(anim + 0x34), R32(anim + 0x38), R32(anim + 0x3c), part, kit ? R32(kit + part * 0x34 + 0x30) >> 24 : 0,
             track ? R32(track) : 0, track ? R32(track + 4) : 0, track ? R32(track + 8) : 0, track ? R32(track + 12) : 0);
    const uint32_t world = R32(0x44aa20), list = R32(world + 0x2b8);
    uint32_t shown = 0;
    for (uint32_t i = 0, n = list ? std::min(R32(world + 0x270), 1000u) : 0; i < n && shown < 8; i++) {
        const uint32_t c = list + i * 64;
        if (R32(c) != obj && R32(c + 4) != obj) continue;
        shown++;
        LOGR("ladder:   touches %08X flags %X at %.3f %.3f %.3f, push %.4f %.4f %.4f, normal %.2f %.2f %.2f", R32(c) == obj ? R32(c + 4) : R32(c),
             R32(c + 0x30), F(c + 8), F(c + 12), F(c + 16), F(c + 20), F(c + 24), F(c + 28), F(c + 32), F(c + 36), F(c + 40));
    }
    if (!shown) LOGR("ladder:   touches nothing");
    std::string s;
    for (uint32_t i = g_count > std::size(g_past) ? g_count - uint32_t(std::size(g_past)) : 0; i < g_count; i++) {
        const Change& p = g_past[i % std::size(g_past)];
        char b[64];
        std::snprintf(b, sizeof b, " | %.3f %u/%X z %.2f", p.at, p.action, p.state, p.z);
        s += b;
    }
    LOGR("ladder:   before (clock action/state height)%s", s.c_str());
    logx::Flush();
}
}  // namespace

// sub_002BEEF0 is the prince's behaviour on a ladder, run once a frame while he is on one: +0x4b4 of his variables is
// 0x445 on it, 0x447 stepping off or landing. The slide's loop (action 300) ends on ground or when the stick is let
// go; its stop (301, 302) and the landing (307) take no input until their animation reports its end.
X86_EXTERN_FUNC(__imp__sub_002BEEF0);
X86_FUNC(sub_002BEEF0) {
    __imp__sub_002BEEF0(ctx, base);
    const uint32_t obj = R32(0x67b6a0), ai = obj ? R32(obj + 0x18) : 0, brain = ai ? R32(ai + 4) : 0, vars = brain ? R32(brain + 0x44) : 0;
    if (!vars || !R32(obj + 0xc) || !R32(obj + 0x14)) return;
    const float now = F(0x758c80);
    const uint32_t action = R32(vars + 0xc4), state = R32(vars + 0x4b4), m = R32(obj + 0xc);
    const float at[3] = {F(m + 48), F(m + 52), F(m + 56)};
    const bool fresh = now < g_seen || now - g_seen > 0.5f;  // a new ladder, or another level
    if (fresh) { g_count = 0; g_told = false; }
    g_seen = now;
    const Change& last = g_past[(g_count - 1) % std::size(g_past)];
    if (!g_count || last.action != action || last.state != state) g_past[g_count++ % std::size(g_past)] = {now, action, state, at[2]};

    // hanging still with the stick alone (284, 285) is the player's choice
    const bool on = state == 0x445 || state == 0x447;
    const bool resting = (action == 284 || action == 285) && !(F(vars + 0xca0) > 0.3f && R32(vars + 0x298) == 2);
    const bool moved = std::fabs(at[0] - g_from[0]) > kMoved || std::fabs(at[1] - g_from[1]) > kMoved || std::fabs(at[2] - g_from[2]) > kMoved;
    if (fresh || !on || resting || moved) {
        if (g_told) LOGR("ladder: free again after %.1f s: clock %.3f action %u state %X, stick %.2f direction %u", now - g_since, now, action, state, F(vars + 0xca0), R32(vars + 0x298));
        g_told = false;
        g_since = now;
        std::copy(at, at + 3, g_from);
    } else if (!g_told && now - g_since > kStill && g_reports < kReports) {
        g_told = true;
        g_reports++;
        Report(obj, vars, now, at);
    }
}
