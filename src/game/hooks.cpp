// Hooks for default.xbe (Prince of Persia: The Sands of Time). A strong definition replaces the recompiled function
// at that address; __imp__sub_XXXXXXXX reaches the original. Host versions of XDK calls are in pop_d3d.cpp.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

using kernel::R32;

// Bring-up tracing: TRACE_FUNC(0033ACA3) logs that function's first stack arguments and its result (eax).
#define TRACE_FUNC(addr)                                                                \
    X86_EXTERN_FUNC(__imp__sub_##addr);                                                 \
    X86_FUNC(sub_##addr) {                                                              \
        uint32_t a0 = R32(ctx.esp + 4), a1 = R32(ctx.esp + 8), a2 = R32(ctx.esp + 12);  \
        __imp__sub_##addr(ctx, base);                                                   \
        LOGR("trace: sub_" #addr "(%08X, %08X, %08X) = %08X", a0, a1, a2, ctx.eax);     \
    }

// The "disc is dirty or damaged" screen: loads the DamagedDisc section, draws its message and never returns.
// 17 places in the game jump here when a file or start-up operation fails. Report who did, from the guest stack,
// before it hangs.
X86_EXTERN_FUNC(__imp__sub_000CB410);
X86_FUNC(sub_000CB410) {
    LOGR("game: damaged disc screen entered, esp %08X; code addresses on the stack:", ctx.esp);
    for (uint32_t i = 0; i < 96; i++) {
        uint32_t v = R32(ctx.esp + i * 4);
        if (v >= 0x11000 && v < 0x369D18) LOGR("  [esp+%03X] %08X", i * 4, v);
    }
    logx::Flush();
    __imp__sub_000CB410(ctx, base);
}

// XAPI start-up 0x337BF2 asks the DVD drive for its Xbox security page (five SCSI MODE SENSE requests through
// NtDeviceIoControlFile 0x4D014) because the certificate allows the game on a DVD only. There is no drive here, so
// the check failed, start-up asked for the dashboard and returned before mapping T: and U: (the save drives); the
// game then divided by U:'s cluster size of 0 when Start was pressed on the title screen. The check passes instead.
X86_FUNC(sub_00337A18) {
    (void)base;
    LOG_FIRST(1, "pop: disc drive check answered by the host");
    ::kernel::Return(ctx, 0, 0);
}

// ---- the game's time step follows the real frame time
// sub_000DB740 runs once a frame and sets the engine's time step (0x470d70 and 0x470d74, seconds; 0x7654e0,
// microseconds) and adds it to its clock (0x758c80). The step is not measured: it is 1 / (the float at 0x7654a4, the
// screen's 60, halved), so 1/30 s whatever the frame took, and the game ran as many times faster as the PC drew more
// than 30 frames a second. Here that float is set before each call so the step is the time the last frame took:
// a whole number of frames a second (all the game's code can express), the rounding carried to the next frame.
// Paused or fast forward: the guest clock, so the game follows. POPSOT_FIXED_STEP=1 leaves the console's step.
X86_EXTERN_FUNC(__imp__sub_000DB740);
X86_FUNC(sub_000DB740) {
    static const bool fixed = std::getenv("POPSOT_FIXED_STEP") != nullptr;
    if (!fixed) {
        static int64_t last = 0;
        static double smooth = 1.0 / 30, carry = 0;
        const int64_t now = ::kernel::GuestNs();
        double took = last ? double(now - last) * 1e-9 : 1.0 / 30;
        last = now;
        took = std::min(std::max(took, 1.0 / 1000), 1.0 / 15);  // a slow frame slows the game, as on the console
        // the measured time wobbles by a fraction of a millisecond around the screen's steady frames: smoothed, or the
        // motion would wobble with it; a real change of rate is taken at once
        if (std::fabs(took - smooth) > smooth * 0.4) smooth = took;
        else smooth += (took - smooth) * 0.1;
        const double want = smooth + carry * 0.05;
        const double rate = std::min(std::max(std::round(1.0 / want), 15.0), 1000.0);
        carry = std::min(std::max(carry + took - 1.0 / rate, -0.1), 0.1);
        const float twice = float(rate * 2);
        std::memcpy(::kernel::HostPtr(0x7654a4), &twice, 4);
        LOG_FIRST(1, "pop: the game's time step follows the frame time (first: 1/%.0f s)", rate);
    }
    __imp__sub_000DB740(ctx, base);
}

// ---- water ripples keep the console's size at any frame rate
// sub_0031AF50 draws an overlay group, the HUD (health, sand tanks and slots, power tanks): its first argument holds
// the elements (+0x14, 64 of them) and the opacity they are all drawn with (+0x10, 0 to 1), which the game moves to
// fade the HUD in and out. Every element's colour comes from sub_00318960, which multiplies by that value, the added
// glows' brightness too; at 0 nothing is drawn. For the call it is scaled by [graphics] hud_opacity, then put back,
// so the game's own fade goes on as it was.
namespace pop { uint32_t g_hud_opacity = 100; }  // %, 100 the game's own
X86_EXTERN_FUNC(__imp__sub_0031AF50);
X86_FUNC(sub_0031AF50) {
    const uint32_t group = R32(ctx.esp + 4), percent = pop::g_hud_opacity;
    if (!group || percent >= 100) {
        __imp__sub_0031AF50(ctx, base);
        return;
    }
    float own;
    std::memcpy(&own, ::kernel::HostPtr(group + 0x10), 4);
    // the game takes 1 and above as fully opaque
    const float scaled = std::clamp(own, 0.0f, 1.0f) * float(percent) / 100.0f;
    std::memcpy(::kernel::HostPtr(group + 0x10), &scaled, 4);
    LOG_FIRST(2, "pop: the HUD (group %08X) is drawn at %u%%: opacity %.2f to %.2f", group, percent, own, scaled);
    __imp__sub_0031AF50(ctx, base);
    std::memcpy(::kernel::HostPtr(group + 0x10), &own, 4);
}

// sub_000525A0 steps one water surface's ripples once a frame (the surface in its first argument; the step is
// 0x7654e0 in seconds, at most 1/30). Each grid point's speed gains the pull of its neighbours times the step, its
// height gains the speed times the step: that part follows the step. Two parts do not: the speed is multiplied by the
// surface's damping (+0x0c, 0.97; +0x28 far from the camera) once a step, not once a 30th of a second, and the drops
// that keep still water moving (+0x1c, a push given for one step) move the water by the push times the step. At 144
// frames a second the ripples were an eighth of the console's and the water, which is drawn only by how its ripples
// bend the scene behind it, could not be seen. For the call the damping is raised to the power of (step / a 30th)
// and the drops' push is scaled by (a 30th / step). POPSOT_WATER_STEP=1 leaves the game's own values.
X86_EXTERN_FUNC(__imp__sub_000525A0);
X86_FUNC(sub_000525A0) {
    static const bool keep = std::getenv("POPSOT_WATER_STEP") != nullptr;
    const uint32_t water = R32(ctx.esp + 4);
    int64_t us;
    std::memcpy(&us, ::kernel::HostPtr(0x7654e0), 8);
    const double part = double(us) * 1e-6 * 30;  // the step in 30ths of a second
    if (keep || !water || part <= 0 || part >= 0.999) {
        __imp__sub_000525A0(ctx, base);
        return;
    }
    auto get = [&](uint32_t at) { float v; std::memcpy(&v, ::kernel::HostPtr(water + at), 4); return v; };
    auto put = [&](uint32_t at, float v) { std::memcpy(::kernel::HostPtr(water + at), &v, 4); };
    const float damp = get(0x0C), drop = get(0x1C), far_damp = get(0x28);
    if (damp > 0 && damp < 1) put(0x0C, float(std::pow(double(damp), part)));
    if (far_damp > 0 && far_damp < 1) put(0x28, float(std::pow(double(far_damp), part)));
    put(0x1C, float(drop / part));
    LOG_FIRST(1, "pop: water ripples keep the console's size (step %.4f s: damping %.3f to %.4f, drops x%.2f)",
              double(us) * 1e-6, damp, get(0x0C), 1 / part);
    __imp__sub_000525A0(ctx, base);
    put(0x0C, damp);
    put(0x1C, drop);
    put(0x28, far_damp);
}

// ---- start-up movies skipped
// sub_0002F540 runs once a frame while a movie plays (0x758538: playing, 0x758550: its name, 0x758548: may be skipped,
// 0x758594: the time it began, 0x758c80: now). After a short wait it asks sub_000DC5A0 (button in ecx, pad in edx)
// whether A or Start was pressed and then ends the movie. For the three movies shown before the title screen (the
// publisher's logo, the Bink logo and the intro) the answer is yes at once, as if Start had been pressed.
// POPSOT_INTROS=1 in the environment plays them as the console does.
static thread_local bool t_skip_movie = false;

X86_EXTERN_FUNC(__imp__sub_000DC5A0);
X86_FUNC(sub_000DC5A0) {
    if (t_skip_movie) {
        ::kernel::Return(ctx, 1, 0);
        return;
    }
    __imp__sub_000DC5A0(ctx, base);
}

static bool IntroMovie() {
    static const bool keep = [] {
        const char* e = std::getenv("POPSOT_INTROS");
        return e && *e && *e != '0';
    }();
    if (keep || !R32(0x758538)) return false;
    char name[16] = {};
    std::memcpy(name, ::kernel::HostPtr(0x758550), sizeof(name) - 1);
    for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
    for (const char* intro : {"ubisoft", "bink", "intro"}) {
        size_t n = std::strlen(intro);
        if (!std::strncmp(name, intro, n) && (name[n] == 0 || name[n] == '.')) return true;
    }
    return false;
}

X86_EXTERN_FUNC(__imp__sub_0002F540);
X86_FUNC(sub_0002F540) {
    if (IntroMovie()) {
        LOG_FIRST(3, "pop: start-up movie %s skipped", static_cast<const char*>(::kernel::HostPtr(0x758550)));
        float began = -1000.0f;  // long ago: the wait before a movie may be skipped is over
        std::memcpy(::kernel::HostPtr(0x758594), &began, 4);
        t_skip_movie = true;
    }
    __imp__sub_0002F540(ctx, base);
    t_skip_movie = false;
}
