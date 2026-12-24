// Features the console game did not have, shared by the three Prince of Persia ports (extras.cpp is the same file in
// each; the addresses are in the game's own hooks): films skipped by holding a button, the camera stick's speed and
// direction, the field of view, and where and how large the HUD is drawn.
#pragma once
#include <cstdint>

#include "core/input.h"
#include "cpu/x86_context.h"

namespace extras {

// the settings
extern bool g_hold_to_skip;                  // a film ends after a button is held, not at a touch
extern bool g_invert_x, g_invert_y;          // the camera stick reversed
extern uint32_t g_speed_x, g_speed_y;        // the camera stick, %
extern uint32_t g_fov;                       // how much wider the view is, %, 100 the game's own
extern uint32_t g_hud_place;                 // 0 at the edges of a wide picture, 1 in its 4:3 middle
extern uint32_t g_hud_size;                  // %, 100 the game's own
constexpr uint32_t kSpeedMin = 20, kSpeedMax = 200, kFovMin = 80, kFovMax = 140, kHudMin = 50, kHudMax = 150;

struct Game {
    uint32_t view;       // guest pointer to the view being drawn
    uint32_t cam;        // the camera within it
    uint32_t held;       // the buttons held, a word for each of the four controllers (bit 0 A, 1 B, 9 Start)
    uint32_t playing;    // not 0 while a film plays
    uint32_t loop;       // the frame a looping film goes back to, -1 none; 0: the game has no such thing
    uint32_t slots;      // elements in a HUD group
    bool (*centred)(uint32_t slot);  // elements that stay in the middle; null: see DrawHud
    bool stretched;      // the HUD's 640 pixels span a wide picture, not its 4:3 middle
    float edge;          // (not stretched) how far out the HUD goes in a picture twice as wide as 4:3, in pixels
    float margin;        // the HUD's distance from the edge at 4:3, as the game has it
    float stick_from = 0;  // how far (0 to 1) the camera's stick is pushed before the game's scripts turn it
};
extern const Game kGame;
float Wider();  // the picture's shape over 4:3, 1 when it is not wide: the game's

void Pad(int port, input::Pad& pad);
// the game's function that turns a stick's two numbers into -1 to 1 (`out`), which its scripts read. `right_stick` is where
// that of the first controller's right one goes: the camera's speed is applied there, after the dead zone is taken off
// and after the limit a stick pushed all the way is held to
void StickValue(X86Context& ctx, uint8_t* base, uint32_t out, uint32_t right_stick, X86Func* original);

// Films. MovieFrame runs once a frame of the game's film loop; SkipAnswer is what the loop is told when it asks
// whether the film was skipped (only with g_hold_to_skip).
void MovieFrame();
bool SkipAnswer();
void DrawPrompt();  // GameInfo::ui: "Hold A to skip"

// an angle whose tangent's half is `times` as large
float WidenAngle(float angle, float times);
// Sets up a view: `original` copies the camera at `source` into the view and sets its projection. The copy's field of
// view is widened by g_fov, the source's stays as the game has it.
void SetUpView(X86Context& ctx, uint8_t* base, uint32_t source, X86Func* original);
// Draws a HUD group in place of the game's function: `update` is what it calls for each element first (in esi)
void DrawHud(X86Context& ctx, uint32_t update);

}  // namespace extras
