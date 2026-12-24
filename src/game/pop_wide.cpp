// Prince of Persia: The Sands of Time: widescreen.
// The game draws a 4:3 picture whatever the television; shown 16:9 it is stretched. Here the view is widened instead
// (more at the sides, the same height, as rePOP does it, https://github.com/FulGerNet/rePOP):
// - everything drawn through the camera is narrowed by 4:3 / the frame's shape about the middle of the 640x480 frame
//   (gpu::g_program_widen), which shown wide has its proportions again and leaves room at the sides;
// - the camera's side culling planes are opened by the same factor, so what lies in the new strips is drawn;
// - the game's 2D (menus, text, prompts) also goes through the camera, so it keeps its 4:3 shape in the middle; flat
//   draws that cover the frame are widened back to cover the picture.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "app/app.h"
#include "core/log.h"
#include "gpu/texture.h"
#include "gpu/vertex.h"
#include "kernel/kernel.h"
#include "gpu/backend.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

namespace pop {
bool g_wide = false;
float Wider();
namespace {
// The game's 2D goes through the same vertex programs as its 3D, on a flat sheet in front of the camera: position =
// v0 times the matrix in c[-92]..c[-89], drawn with the depth test off. Such a draw has one w for every vertex.
bool Flat(const gpu::State& s, uint32_t start, uint32_t count, const uint8_t* indices, float& x0, float& x1, float& y0,
          float& y1) {
    if (s.vs_handle < 0x10000 || !s.vs || !count || s.rs[gpu::kRsZEnable]) return false;
    const gpu::VertexShader::Input& in = s.vs->inputs[0];
    if (in.type != 0x32 || in.stream < 0 || in.stream >= int(s.streams.size())) return false;  // D3DVSDT_FLOAT3
    const auto& st = s.streams[size_t(in.stream)];
    if (!st.vb) return false;
    const auto& cx = s.vsc[4];
    const auto& cy = s.vsc[5];
    const auto& cw = s.vsc[7];
    const auto& vo = s.vsc[1];
    const auto& vs = s.vsc[2];
    uint32_t tw = 0, th = 0;
    gpu::SurfaceSize(s.rt, tw, th);
    if (!tw || !th) return false;
    uint32_t data = mem::VirtualFromPhysical(kernel::R32(st.vb + 4));
    float w0 = 0;
    x0 = y0 = 1e30f;
    x1 = y1 = -1e30f;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t v = indices ? uint32_t(indices[i * 2] | indices[i * 2 + 1] << 8) + s.base_vertex : start + i;
        float q[3];
        std::memcpy(q, kernel::HostPtr(data + v * st.stride + in.offset), 12);
        float w = q[0] * cw[0] + q[1] * cw[1] + q[2] * cw[2] + cw[3];
        if (i == 0) w0 = w;
        if (w <= 1e-4f || std::fabs(w - w0) > 1e-4f * w0) return false;  // a 3D draw
        // then the program's own step to pixels: * c[-94] / w + c[-95]
        float x = (q[0] * cx[0] + q[1] * cx[1] + q[2] * cx[2] + cx[3]) * vs[0] / w + vo[0];
        float y = (q[0] * cy[0] + q[1] * cy[1] + q[2] * cy[2] + cy[3]) * vs[1] / w + vo[1];
        x = x * 2 / float(tw) - 1;
        y = 1 - y * 2 / float(th);
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
    }
    return true;
}

// how much wider than 4:3 the picture is shown (1 without widescreen)
}  // namespace
float Wider() { return app::Widescreen() ? std::max(app::FrameAspect() / (4.0f / 3.0f), 1.0f) : 1.0f; }

namespace {
// A flat draw on the screen. The 3D narrowing (g_program_widen, below) takes every draw through the camera, the flat
// ones with it: text, menus and prompts so keep their 4:3 shape about the middle. One that reaches both edges (a
// fade, a backdrop, the cinematics' black bars) is widened back to cover the picture.
bool Place(const gpu::State& s, float x0, float x1, float y0, float y1, float& a, float& b) {
    (void)y0, (void)y1;
    const float wider = Wider();
    if (wider <= 1.001f || s.vs_handle < 0x10000) return false;  // (below: a fixed function draw)
    uint32_t w = 0, h = 0;
    gpu::SurfaceSize(s.rt, w, h);
    if (w < 640 || w * 3 != h * 4) return false;      // the bloom's small targets, shadows: not narrowed either
    if (x0 > -0.98f || x1 < 0.98f) return false;      // not edge to edge
    a = wider;
    b = 0.0f;
    return true;
}
}  // namespace

void WideInit() {
    if (std::getenv("POPSOT_WIDE_OFF")) return;  // testing: the 4:3 picture stretched, as the game alone leaves it
    g_wide = true;
    gpu::g_ortho_place = Place;
    gpu::g_ortho_place_programs = true;
    gpu::g_program_extent = Flat;
    gpu::g_program_widen_lookups = true;  // water reads the scene behind it by screen position
    gpu::g_movie_shape = gpu::kMovie43;  // the films fill their 4:3 frame: "fit" shows all of it, with bars at the sides
    // every screen from 3:2 to 32:9 is filled: the view is widened by the frame's own shape
    app::g_min_frame_aspect = 1.5f;
    app::g_max_frame_aspect = 32.0f / 9.0f;
    // the picture is drawn at the screen's own width: at 4:3's, three quarters of a 16:9 screen's, it was stretched
    // sideways and came out softer. POPSOT_NARROW_TARGETS=1 (testing) draws it so.
    gpu::g_wide_targets = !std::getenv("POPSOT_NARROW_TARGETS");
}
}  // namespace pop

// ---- culling
// sub_002FD810 (Jade's CAM_Engine_ComputePlans; the camera in esi) makes the view's culling planes for a perspective
// camera (bit 0 of its first byte): half the field of view h = [cam + 0x0C] * [0x429354], then the side planes from
// cos h (cam + 0x70, negated at + 0x64) and sin h (+ 0x78 and + 0x6C), and the top and bottom ones from the same
// angle. The side planes are set again for the widened half angle atan(wider * tan h).
X86_EXTERN_FUNC(__imp__sub_002FD810);
X86_FUNC(sub_002FD810) {
    const uint32_t cam = ctx.esi;
    __imp__sub_002FD810(ctx, base);
    const float wider = pop::g_wide ? pop::Wider() : 1.0f;
    gpu::g_program_widen = wider > 1.001f ? 1.0f / wider : 0.0f;
    if (wider <= 1.001f || !(kernel::R32(cam) & 1)) return;
    float fov, k;
    std::memcpy(&fov, kernel::HostPtr(cam + 0x0C), 4);
    std::memcpy(&k, kernel::HostPtr(0x429354), 4);
    const float h = fov * k;
    if (!(h > 0.0f && h < 1.5f)) return;
    const float h2 = std::atan(wider * std::tan(h));
    const float c = std::cos(h2), sn = std::sin(h2), nc = -c;
    std::memcpy(kernel::HostPtr(cam + 0x70), &c, 4);
    std::memcpy(kernel::HostPtr(cam + 0x64), &nc, 4);
    std::memcpy(kernel::HostPtr(cam + 0x78), &sn, 4);
    std::memcpy(kernel::HostPtr(cam + 0x6C), &sn, 4);
    LOG_FIRST(1, "pop: widescreen: the view is %.3f times wider, side culling at %.3f rad (was %.3f)", wider, h2, h);
}
