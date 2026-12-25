// Prince of Persia: The Sands of Time: the bloom option ([graphics] bloom: off, original, high, very_high).
//
// The game's bloom, each frame after the scene is drawn (640x480, target S):
//   S -> 320x240 -> 160x120 -> 80x60 -> 40x30 -> 20x15 -> 10x7, each size blurred between two targets of its own,
//   then two additive draws (blend ONE, ONE) over S: one reading the 10x7 target first, one the 160x120 target.
// A second effect follows, a soft focus: S -> 320x240 (the same target) -> 160x120 -> 80x60, blended over S by alpha.
// It is not bloom: [graphics] soft_focus = false leaves out its draw over S (an alpha blend, SRC_ALPHA and
// INV_SRC_ALPHA, of a texture that is one of the small targets).
//
// Nothing here knows the targets' addresses: they are found each frame from the draws themselves. A draw into the
// scene's target that adds (ONE, ONE) a texture which is one of the small targets is a bloom draw; the targets that
// led to that texture, by way of each draw's first texture, are the bloom's.
//   off        the bloom draws are left out
//   original   the bloom's targets keep the console's sizes whatever the render resolution
//   high       twice the console's sizes
//   very_high  four times
// (Direct3D 12; under Vulkan the targets follow the render resolution, and off still works.)
#include <atomic>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/log.h"
#include "gpu/ext.h"
#include "gpu/texture.h"
#include "xdk/d3d8.h"

namespace pop {
uint32_t g_bloom = 0;  // 0 off, 1 original, 2 high, 3 very high
bool g_soft_focus = false;

namespace {
std::mutex g_mu;
std::unordered_set<uint32_t> g_chain;  // the bloom's targets, by where their pixels are in the console's memory
std::atomic<uint32_t> g_chain_gen{0};

uint32_t Addr(uint32_t a) { return a & 0x0FFFFFFF; }  // (targets are named by physical address, textures by virtual)

// a size the scene is halved to: 320x240 down to 10x7
bool Small(uint32_t w, uint32_t h) {
    for (int n = 1; n <= 6; n++)
        if (w == 640u >> n && h == 480u >> n) return true;
    return false;
}

// on the game's thread, every draw; true leaves the draw out
bool Draw(const gpu::State& s) {
    static std::unordered_map<uint32_t, std::unordered_set<uint32_t>> from;  // small target -> what was drawn into it
    static std::unordered_set<uint32_t> found;                               // this frame's bloom targets
    uint32_t w = 0, h = 0;
    gpu::SurfaceSize(s.rt, w, h);
    const uint32_t rt = Addr(s.rt.data);
    gpu::TextureDesc td{};
    const uint32_t tex = s.textures[0] && gpu::Describe(s.textures[0], td) ? Addr(td.data) : 0;
    if (Small(w, h)) {
        if (tex && from.size() < 64) from[rt].insert(tex);
        return false;
    }
    if (w < 640) return false;  // some other target (shadows)
    const bool adds = s.simple[0x304 / 4] && s.simple[0x344 / 4] == 1 && s.simple[0x348 / 4] == 1;
    if (adds && tex && from.count(tex)) {
        // a bloom draw: its texture and everything that texture was made from
        std::vector<uint32_t> todo{tex};
        while (!todo.empty()) {
            uint32_t t = todo.back();
            todo.pop_back();
            if (!found.insert(t).second) continue;
            auto it = from.find(t);
            if (it == from.end()) continue;
            for (uint32_t u : it->second)
                if (from.count(u)) todo.push_back(u);
        }
        return g_bloom == 0;
    }
    // the soft focus: a small target blended over the scene by alpha
    const bool soft = s.simple[0x304 / 4] && s.simple[0x344 / 4] == 0x302 && s.simple[0x348 / 4] == 0x303 && tex &&
                      from.count(tex);
    if (soft) LOG_FIRST(1, "pop: the soft focus draw is %s", g_soft_focus ? "made" : "left out");
    if (!found.empty()) {
        // the first draw to the scene after the bloom's: the frame's bloom targets are known
        std::lock_guard<std::mutex> lock(g_mu);
        if (found != g_chain) {
            g_chain = found;
            g_chain_gen++;
            LOG_FIRST(4, "pop: bloom uses %zu small targets", found.size());
        }
        found.clear();
        from.clear();
    }
    return soft && !g_soft_focus;
}

// on the render thread: the bloom's targets at the option's size
class BloomTargets : public gpu::Extension {
public:
    bool Settings() override {
        const uint32_t level = g_bloom, gen = g_chain_gen.load();
        // off and original share a size; a change of the targets or of the size makes them again
        const uint32_t size = level < 2 ? 1 : level;
        const bool changed = seen_ && (size != size_ || gen != gen_);
        seen_ = true;
        size_ = size;
        gen_ = gen;
        return changed;
    }
    void MakeTarget(const gpu::Surface& s, bool depth, uint32_t gw, uint32_t gh, float& scale, DXGI_FORMAT&) override {
        if (depth || !Small(gw, gh)) return;
        std::lock_guard<std::mutex> lock(g_mu);
        if (!g_chain.count(Addr(s.data))) return;
        scale = g_bloom == 3 ? 4.0f : g_bloom == 2 ? 2.0f : 1.0f;
        LOG_FIRST(8, "pop: bloom target %ux%u made %.0fx the console's size", gw, gh, scale);
    }

private:
    bool seen_ = false;
    uint32_t size_ = 0, gen_ = 0;
};
}  // namespace

void BloomInit() {
    gpu::SetExtension(std::make_unique<BloomTargets>());
    d3d::g_guest_skip_draw = Draw;
}
}  // namespace pop
