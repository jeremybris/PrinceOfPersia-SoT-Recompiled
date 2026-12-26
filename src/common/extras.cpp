// See extras.h. The same file in the ports of The Sands of Time, Warrior Within and The Two Thrones.
#include "extras.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include <imgui.h>

#include "core/log.h"
#include "kernel/kernel.h"
#include "xdk/movie_end.h"

using kernel::R32;
using kernel::W32;

namespace extras {

bool g_hold_to_skip = true;
bool g_invert_x = false, g_invert_y = false;
uint32_t g_speed_x = 100, g_speed_y = 100;
uint32_t g_fov = 100;
uint32_t g_hud_place = 0;
uint32_t g_hud_size = 100;

namespace {

float RF(uint32_t va) {
    float f;
    std::memcpy(&f, kernel::HostPtr(va), 4);
    return f;
}
void WF(uint32_t va, float f) { std::memcpy(kernel::HostPtr(va), &f, 4); }

int16_t Flip(int16_t v) { return int16_t(std::min(-int32_t(v), 32767)); }

// a stick's value at a camera speed: the share of it past where the camera starts to turn is what is scaled
float AtSpeed(float v, uint32_t percent) {
    const float from = kGame.stick_from, push = std::fabs(v);
    if (push <= from) return v;
    return std::copysign(from + (push - from) * float(std::clamp(percent, kSpeedMin, kSpeedMax)) / 100.0f, v);
}

}  // namespace

void Pad(int, input::Pad& pad) {
    if (g_invert_x) pad.rx = Flip(pad.rx);
    if (g_invert_y) pad.ry = Flip(pad.ry);
}

void StickValue(X86Context& ctx, uint8_t* base, uint32_t out, uint32_t right_stick, X86Func* original) {
    constexpr uint32_t kPadBytes = 0xDC, kPads = 4;
    original(ctx, base);
    const uint32_t at = out - right_stick;
    if (at >= kPadBytes * kPads || at % kPadBytes) return;
    WF(out, AtSpeed(RF(out), g_speed_x));
    WF(out + 4, AtSpeed(RF(out + 4), g_speed_y));
}

// ---- films

namespace {

using clock = std::chrono::steady_clock;
constexpr double kHoldSeconds = 0.8;
constexpr float kPromptSeconds = 2.5f, kPromptFade = 0.5f;

double Now() {
    static const clock::time_point first = clock::now();
    return std::chrono::duration<double>(clock::now() - first).count() + 1;
}

bool g_playing = false, g_ready = false, g_done = false;  // the game's thread alone
double g_down = 0, g_done_at = 0;
// for the picture, which another thread may draw
std::atomic<bool> g_shown{false};
std::atomic<float> g_progress{0};
std::atomic<double> g_touched{0};

bool ButtonHeld() {
    constexpr uint32_t kButtons = 1u << 0 | 1u << 1 | 1u << 9;  // A, B, Start
    uint32_t held = 0;
    for (uint32_t i = 0; i < 4; i++) held |= R32(kGame.held + i * 4);
    return held & kButtons;
}

}  // namespace

void MovieFrame() {
    const bool playing = g_hold_to_skip && R32(kGame.playing);
    if (!playing || !g_playing) {
        g_ready = g_done = false;
        g_down = 0;
        g_progress = 0;
        g_touched = 0;
        bink::g_end_film = false;
    }
    g_playing = playing;
    g_shown = playing;
    if (!playing) return;
    const double now = Now();
    // a button still down from the menu that started the film does not count
    if (!ButtonHeld()) {
        g_ready = true;
        g_down = 0;
        if (!g_done) g_progress = 0;
    } else if (g_ready) {
        if (!g_down) g_down = now;
        g_touched = now;
        g_progress = float(std::min((now - g_down) / kHoldSeconds, 1.0));
        if (!g_done && now - g_down >= kHoldSeconds) {
            g_done = true;
            g_done_at = now;
            LOGR("film skipped: a button was held");
        }
    }
    // The loop ends the film itself when it is told so (SkipAnswer). One it does not let the player skip never asks:
    // that one is run to its last frame instead, and ends as if it had been watched.
    if (g_done && now - g_done_at > 0.25 && (!kGame.loop || R32(kGame.loop) == ~0u)) bink::g_end_film = true;
}

bool SkipAnswer() { return g_done; }

void DrawPrompt() {
    const double touched = g_touched;
    if (!g_shown || touched <= 0) return;
    const float t = float(Now() - touched);
    if (t > kPromptSeconds) return;
    const float alpha = std::clamp((kPromptSeconds - t) / kPromptFade, 0.0f, 1.0f);
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* font = ImGui::GetFont();
    const float size = std::max(vp->Size.y * 0.030f, 14.0f), r = size * 0.72f;
    const char* text = "Hold to skip";
    const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    const ImVec2 c(vp->Pos.x + vp->Size.x - size * 2.2f, vp->Pos.y + vp->Size.y - size * 4.8f);  // above the port's own notes
    auto ink = [alpha](int red, int green, int blue, float a) { return IM_COL32(red, green, blue, int(255 * a * alpha)); };
    const ImVec2 a(c.x - r - size * 0.5f - ts.x, c.y - ts.y * 0.5f);
    dl->AddRectFilled({a.x - size * 0.6f, c.y - r * 1.5f}, {c.x + r * 1.5f, c.y + r * 1.5f}, ink(0, 0, 0, 0.55f), r * 1.5f);
    dl->AddText(font, size, a, ink(236, 228, 208, 1), text);
    dl->AddCircle(c, r, ink(236, 228, 208, 0.35f), 40, size * 0.14f);
    if (const float p = g_progress; p > 0) {
        constexpr float kTop = -1.5707963f;
        dl->PathArcTo(c, r, kTop, kTop + p * 6.2831853f, 40);
        dl->PathStroke(ink(240, 196, 96, 1), 0, size * 0.18f);
    }
}

// ---- the field of view

float WidenAngle(float angle, float times) {
    if (!(angle > 0.01f && angle < 3.0f)) return angle;
    return std::min(2 * std::atan(times * std::tan(angle / 2)), 2.9f);
}

void SetUpView(X86Context& ctx, uint8_t* base, uint32_t source, X86Func* original) {
    const float times = float(std::clamp(g_fov, kFovMin, kFovMax)) / 100.0f;
    // the source's own camera: whether it is a perspective one is at +0xA0, its field of view at +0xAC
    const uint32_t angle = source + 0xAC;
    const float own = RF(angle);
    if (times == 1.0f || !(own > 0.01f && own < 3.0f)) return original(ctx, base);
    WF(angle, WidenAngle(own, times));
    original(ctx, base);
    WF(angle, own);
    // The game's 2D stands on a sheet in front of the camera, placed by the camera's focal lengths. They are worked
    // out when the camera is made, for its own angle: set for this one the 2D keeps its size.
    const uint32_t cam = R32(kGame.view) + kGame.cam;
    if (!(R32(cam) & 1)) return;
    const float focal = RF(cam + 0x24) / 2 / std::tan(RF(cam + 0x0C) / 2);
    WF(cam + 0x14, focal);
    WF(cam + 0x18, focal);
    LOG_FIRST(1, "camera: field of view %.3f widened to %.3f", own, RF(cam + 0x0C));
}

// ---- the HUD

void DrawHud(X86Context& ctx, uint32_t update) {
    const X86Context saved = ctx;
    const uint32_t group = R32(ctx.esp + 4);
    const uint32_t cam = R32(kGame.view) + kGame.cam;
    uint32_t own[0x44 / 4];
    std::memcpy(own, kernel::HostPtr(cam), sizeof(own));
    auto element = [group](uint32_t i) { return R32(group + 0x14 + i * 4); };
    for (uint32_t i = 0; i < kGame.slots; i++) {
        if (!element(i)) continue;
        ctx.esi = element(i);
        kernel::CallGuest(ctx, update, {});
    }
    const float width = RF(cam + 0x24), height = RF(cam + 0x28);
    const int32_t left = int32_t(R32(cam + 0x3C)), top = int32_t(R32(cam + 0x40));
    const float angle = RF(cam + 0x0C), wider = Wider();
    const float size = float(std::clamp(g_hud_size, kHudMin, kHudMax)) / 100.0f;
    const bool edges = g_hud_place == 0;
    // Without a list of its own (kGame.centred) the game's HUD is the group that begins in the top left corner; other
    // groups (the pictures and arrows of the page that loads a game) are drawn as the game has them.
    bool corner = kGame.centred != nullptr;
    for (uint32_t i = 0; i < kGame.slots && !corner; i++) {
        const uint32_t e = element(i);
        corner = e && RF(group) + RF(e + 0x30) < 0.08f && RF(group + 4) + RF(e + 0x34) < 0.1f;
    }
    static const bool list = std::getenv("XBE_HUD_LIST") != nullptr;  // tests: where each element is
    for (uint32_t i = 0; i < kGame.slots; i++) {
        const uint32_t e = element(i);
        if (!e || !(R32(e + 8) & 1)) continue;
        const float x = RF(group) + RF(e + 0x30) + RF(e + 0x38) / 2, y = RF(group + 4) + RF(e + 0x34) + RF(e + 0x3C) / 2;
        const bool middle = !corner || (kGame.centred && kGame.centred(i));
        if (list) {
            static uint64_t seen[4096] = {};  // each element once for each place it has
            const uint64_t key = (uint64_t(group) << 32 | i << 24) ^ uint64_t(x * 1000) << 12 ^ uint64_t(y * 1000);
            uint64_t& was = seen[(key ^ key >> 23) % 4096];
            if (was != key) LOGR("hud: group %08X slot %u at %.3f, %.3f size %.3f x %.3f", group, i, x, y, RF(e + 0x38), RF(e + 0x3C));
            was = key;
        }
        // A stretched HUD (kGame.stretched) counts from edge to edge whatever the picture's shape: narrowed it keeps
        // its proportions, and its left edge is the picture's own. Otherwise the game's 640 pixels are the 4:3 middle
        // of the picture, and what lies further out has places below 0. The HUD grows from its corner.
        const float across = kGame.stretched && corner ? 1 / wider : 1.0f, grown = corner ? size : 1.0f;
        float dx = width / 2 * (1 - across);  // the 4:3 middle's left edge
        if (middle) dx = width / 2 * (1 - across * grown);
        else if (edges) dx = kGame.stretched ? 0.0f : (1 - wider) * kGame.edge * width / 640.0f + kGame.margin;
        else dx += kGame.margin;
        const float dy = 0;
        WF(cam + 0x24, width * grown * across);
        WF(cam + 0x28, height * grown);
        W32(cam + 0x3C, uint32_t(left + int32_t(std::lround(dx))));
        W32(cam + 0x40, uint32_t(top + int32_t(std::lround(dy))));
        if (angle > 0.01f && angle < 3.0f) {
            const float focal = width / 2 / std::tan(angle / 2);
            WF(cam + 0x14, focal);
            WF(cam + 0x18, focal);
        }
        ctx.ecx = e;
        kernel::CallGuest(ctx, R32(R32(e) + 4), {group});
    }
    std::memcpy(kernel::HostPtr(cam), own, sizeof(own));
    ctx.ebx = saved.ebx, ctx.esi = saved.esi, ctx.edi = saved.edi, ctx.ebp = saved.ebp;
    ctx.esp = saved.esp;
    kernel::Return(ctx, 1, 0);
}

}  // namespace extras

// [[hook]]s in config/game.toml, in place of six "add [eax], edx" of the film player. They keep count of the film's
// bytes read ahead, from two threads: one reads the file, the game's takes the frames. The console's one processor core
// ran each add whole; here two could overlap and one be lost. The player then took bytes that had not been read yet
// for a frame, and its sound decoder ran past the end of them (a crash as a film was skipped, which counts thousands
// of frames at once). The flags the add would set are not read.
bool FilmCount(X86Context& ctx, uint8_t* base) {
    __atomic_fetch_add(reinterpret_cast<uint32_t*>(base + ctx.eax), ctx.edx, __ATOMIC_SEQ_CST);
    return true;
}
