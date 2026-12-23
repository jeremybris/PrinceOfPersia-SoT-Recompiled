#include <cstdlib>
#include <filesystem>
#include <system_error>

#include "app/app.h"
#include "xdk/d3d8.h"

namespace pop {
void Ui(double fps);  // game/pop_menu.cpp
extern uint32_t g_bloom;  // game/pop_bloom.cpp
extern bool g_soft_focus;
extern uint32_t g_hud_opacity;  // game/hooks.cpp
void BloomInit();
void WideInit();  // game/pop_wide.cpp
void DebugPad(int port, input::Pad& pad);  // game/pop_debug.cpp: scripted presses for test runs, off otherwise
// The game's gamma ramp (console contrast) is off unless the settings turn it on: it pushes dark tones down, level 16
// to 7, which a television of the time lifted again and a monitor shows as black (the fallen soldiers of the first
// courtyard). Set before the settings load.
const bool kRampDefault = (d3d::g_title_ramp = false);
// The game creates its device with a presentation interval of two vertical blanks (30 frames a second on the
// console) and steps its world by 1/30 s a frame. Here the step follows the real frame time instead (hooks.cpp,
// sub_000DB740), so no wait is needed; POPSOT_BLANKS=2 with POPSOT_FIXED_STEP=1 is the console's pace.
void Init() {
    // Shader recording for the release's seed: with a file named record-shaders.txt beside the exe, every shader the
    // game uses is added to shaders.seed there (the runtime's XBE_SHADER_RECORD), the list a later start compiles
    // ahead. Played through the game, that file and the shader cache's pipelines.bin (as pipelines.seed) go in a release.
    std::error_code ec;
    if (!std::getenv("XBE_SHADER_RECORD") && std::filesystem::exists(app::ExeDir() / "record-shaders.txt", ec))
        {
        const auto file = (app::ExeDir() / "shaders.seed").u8string();
#ifdef _WIN32
        _putenv_s("XBE_SHADER_RECORD", reinterpret_cast<const char*>(file.c_str()));
#else
        setenv("XBE_SHADER_RECORD", reinterpret_cast<const char*>(file.c_str()), 1);
#endif
    }
    const char* e = std::getenv("POPSOT_BLANKS");
    d3d::g_swap_blanks = e ? uint32_t(std::atoi(e)) : 0;
    BloomInit();
    WideInit();
}
}

// what the runtime asks of the game; strings must be set, hooks may stay null
const app::GameInfo app::kGame = {
    .title = L"Prince of Persia: The Sands of Time",              // window and splash
    .short_title = L"Prince of Persia",               // message boxes
    .name = L"POPSoT",                      // window classes, crash dumps, handover event
    .log = "popsot",                        // log file prefix
    .settings = "settings.toml",          // settings file beside the exe
    .splash = L"splash",                  // optional splash.png or splash.bmp beside the exe
    .missing = L"Put the game in the assets folder: its disc image (.iso), or default.xbe with its folders beside it.",
    .images = {{"default.xbe", "POPSoT"}},  // each recompiled xbe and its exe, for title launches
    .options = {{"graphics", "bloom", cfg::Type::Choice, "Bloom",
                 "The game's glow around bright things: fire, windows, the sky.\nOff: no bloom.\nOriginal: as the "
                 "console drew it.\nHigh and Very High: the same bloom drawn at twice and four times the "
                 "resolution, which is steadier and less blocky.",
                 nullptr, &pop::g_bloom, nullptr, 0, 0, {"off", "original", "high", "very_high"}, nullptr, nullptr,
                 {"Off", "Original", "High", "Very High"}},
                {"graphics", "soft_focus", cfg::Type::Bool, "Soft focus",
                 "The game lays a blurred copy of the picture over itself, for a soft, hazy look. Off: the picture "
                 "is left sharp.",
                 &pop::g_soft_focus},
                {"graphics", "hud_opacity", cfg::Type::Int, "HUD opacity",
                 "How solid the health bar, sand tanks and power tanks are drawn, in %. 100: as the console drew them. "
                 "Lower: see-through. 0: hidden.",
                 nullptr, &pop::g_hud_opacity, nullptr, 0, 100},
                {"graphics", "console_contrast", cfg::Type::Bool, "Console contrast",
                 "The console darkened the picture's shadows on its way to the television. On: as the console showed "
                 "it, with deep shadows that can hide dark things, such as fallen soldiers. Off: the picture as the "
                 "game drew it.",
                 &d3d::g_title_ramp}},
    .load = nullptr,                      // reads more from the settings file's toml::table
    .save = nullptr,                      // writes more into it
    .init = pop::Init,                   // after the settings load, before the window and boot
    .loaded = nullptr,                    // image in memory, before its entry point runs
    .window = nullptr,                    // the game window is up
    .message = nullptr,                   // window messages first; true takes one
    .ui = pop::Ui,                         // the note that F10 / Back + Start open the recomp settings
    .pad = pop::DebugPad,                    // changes a polled pad
    .rumble = nullptr,                    // changes a rumble before it is set
    .live_settings = {"graphics.bloom", "graphics.soft_focus", "graphics.hud_opacity", "graphics.console_contrast"},  // the game's settings the menu changes while playing
    .languages = 1u << 1 | 1u << 4 | 1u << 5,  // the USA disc has English, French and Spanish (console languages 1, 4, 5)
};
