#pragma once
// The first start's progress screen: the shaders and pipelines of the release's seed are made before the game goes on,
// with a bar, so none is still being made when something is first drawn (such a draw is left out until its shader is
// ready: the character blinked out). Done once for a seed, a graphics card and its driver (a minor file beside the
// shader cache remembers it); the starts after that make them again in the background, from the driver's own cache.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <imgui.h>

#include "app/app.h"
#include "core/log.h"
#include "gpu/shaders.h"

namespace gpu {

// what the threads making them have done
struct WarmProgress {
    std::atomic<size_t> total{0}, done{0}, failed{0};
    std::atomic<bool> running{false};
    float Part() const {
        const size_t t = total, d = done;
        return t ? std::min(float(d) / float(t), 1.0f) : 0.0f;
    }
};

// test aid, XBE_WARM_DELAY=<ms>: each pipeline takes that much longer, as on a PC whose driver has none of them yet
inline void WarmTestDelay() {
    static const int ms = std::getenv("XBE_WARM_DELAY") ? std::atoi(std::getenv("XBE_WARM_DELAY")) : 0;
    if (ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

// names the seed files beside the executable and the card and driver they were prepared for; empty without a seed
inline std::string WarmStamp(std::initializer_list<const char*> seeds, const std::string& card) {
    uint64_t h = 0;
    bool any = false;
    for (const char* name : seeds) {
        FILE* f = _wfopen((app::ExeDir() / name).c_str(), L"rb");
        if (!f) continue;
        std::vector<uint8_t> part(1 << 20);
        while (const size_t n = std::fread(part.data(), 1, part.size(), f)) {
            h = Hash(part.data(), n, h + 1);
            any = true;
        }
        std::fclose(f);
    }
    if (!any) return {};
    char text[24];
    std::snprintf(text, sizeof(text), "%016llx ", static_cast<unsigned long long>(h));
    return text + card;
}

inline bool WarmDoneBefore(const std::filesystem::path& file, const std::string& stamp) {
    std::string have(stamp.size() + 1, '\0');
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return false;
    have.resize(std::fread(have.data(), 1, have.size(), f));
    std::fclose(f);
    return have == stamp;
}

inline void DrawWarmScreen(float part) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 at = vp->Pos, size = vp->Size;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImFont* font = ImGui::GetFont();
    const float major = std::max(size.y / 26.0f, 14.0f), minor = std::max(size.y / 38.0f, 12.0f);
    const float wide = std::min(size.x * 0.6f, size.y * 1.1f);
    const float left = at.x + (size.x - wide) * 0.5f, top = at.y + size.y * 0.42f;
    auto line = [&](float x, float y, float px, ImU32 colour, const char* text, bool right = false) {
        if (right) x -= font->CalcTextSizeA(px, FLT_MAX, 0.0f, text).x;
        dl->AddText(font, px, ImVec2(x, y), colour, text);
    };
    char percent[16];
    std::snprintf(percent, sizeof(percent), "%d%%", int(part * 100.0f));
    dl->AddRectFilled(at, ImVec2(at.x + size.x, at.y + size.y), IM_COL32(10, 11, 10, 255));
    line(left, top, major, IM_COL32(227, 232, 219, 255), "Preparing shaders");
    line(left + wide, top + major - minor, minor, IM_COL32(145, 153, 138, 255), percent, true);
    const float bar = top + major * 1.5f, thick = major * 0.6f;
    dl->AddRectFilled(ImVec2(left, bar), ImVec2(left + wide, bar + thick), IM_COL32(28, 33, 26, 255));
    dl->AddRectFilled(ImVec2(left, bar), ImVec2(left + wide * part, bar + thick), IM_COL32(145, 158, 130, 255));
    const char* note = "Only on the first start, and after an update of the game or the graphics driver.";
    // a wide font's line made to fit the bar
    const float need = font->CalcTextSizeA(minor, FLT_MAX, 0.0f, note).x;
    line(left, bar + thick + minor * 0.8f, need > wide ? minor * wide / need : minor, IM_COL32(145, 153, 138, 255), note);
}

// Waits here, on the renderer's thread, until p is done. step: work the wait must do itself; frame: shows one frame of
// the screen. A preparation over within a moment shows nothing.
template <class Step, class Frame>
void HoldForWarmUp(WarmProgress& p, const std::filesystem::path& file, const std::string& stamp, Step step, Frame frame) {
    using namespace std::chrono;
    // a window handed over from a previous instance stays hidden: that instance has prepared them
    if (stamp.empty() || app::HandingOver() || WarmDoneBefore(file, stamp)) return;
    const auto start = steady_clock::now();
    auto after = [&](milliseconds t) { return steady_clock::now() - start >= t; };
    bool shown = false;
    for (step(); p.running; step()) {
        if (!after(milliseconds(300))) {
            std::this_thread::sleep_for(milliseconds(5));
            continue;
        }
        if (!shown) app::SplashFirstFrame();  // the window opens now, not at the game's first frame
        shown = true;
        frame();
        std::this_thread::sleep_for(milliseconds(10));
    }
    LOGR("shaders: %zu of %zu prepared before the start (%zu could not be made), %.1f s%s", p.done.load(), p.total.load(),
         p.failed.load(),
         duration<double>(steady_clock::now() - start).count(), shown ? "" : " (no progress screen)");
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    if (FILE* f = _wfopen(file.c_str(), L"wb")) {
        std::fwrite(stamp.data(), 1, stamp.size(), f);
        std::fclose(f);
    }
}

}  // namespace gpu
