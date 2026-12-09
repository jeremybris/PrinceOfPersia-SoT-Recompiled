#include <cstdlib>

#include "app/app.h"
#include "xdk/d3d8.h"

namespace pop {
void Ui(double fps);  // game/pop_menu.cpp
void DebugPad(int port, input::Pad& pad);  // game/pop_debug.cpp: scripted presses for test runs, off otherwise
// The game creates its device with a presentation interval of two vertical blanks (30 frames a second on the
// console) and steps its world by 1/30 s a frame. Here the step follows the real frame time instead (hooks.cpp,
// sub_000DB740), so no wait is needed; POPSOT_BLANKS=2 with POPSOT_FIXED_STEP=1 is the console's pace.
void Init() {
    const char* e = std::getenv("POPSOT_BLANKS");
    d3d::g_swap_blanks = e ? uint32_t(std::atoi(e)) : 0;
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
    .options = {},                        // game settings kept in the settings file
    .load = nullptr,                      // reads more from the settings file's toml::table
    .save = nullptr,                      // writes more into it
    .init = pop::Init,                   // after the settings load, before the window and boot
    .loaded = nullptr,                    // image in memory, before its entry point runs
    .window = nullptr,                    // the game window is up
    .message = nullptr,                   // window messages first; true takes one
    .ui = pop::Ui,                         // the note that F10 / Back + Start open the recomp settings
    .pad = pop::DebugPad,                    // changes a polled pad
    .rumble = nullptr,                    // changes a rumble before it is set
};
