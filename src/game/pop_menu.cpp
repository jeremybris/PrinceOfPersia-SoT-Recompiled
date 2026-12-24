// Prince of Persia: The Sands of Time: the way into the recomp's settings menu.
//
// A fifth row, "Recomp", in the game's own Options list (Sound, Display, Camera, Controller). Choosing it opens the
// runtime's settings menu (sdk/runtime/app/overlay.cpp), which F10 or Back + Start also open anywhere. The same way,
// a "Quit Game" row in the main menu and a "Quit to Desktop" row in the pause menu, which close the game (kLists).
//
// The game's menus are objects its scripts build once from classes in default.xbe:
//   menu     (vtable 0x41F4F8)  +0x28 its rows (a vector), +0x84 state, +0x90 the selected row
//   row      (vtable 0x41F90C)  +0x0C triggers, +0x5C and +0x6C the effects run when it gains and loses the
//                               selection, +0x98 enabled, +0x9C the group it shows
//   group    (vtable 0x41F814)  +0x0C its texts, +0x34 shown, +0x3C how far it is lit
//   text     (vtable 0x41F838)  +0x04 the object that draws strings, +0x08 which of that object's strings,
//                               +0x14 and +0x18 colours, +0x1C position, +0x34 text file, +0x38 entry in it
//   trigger  (vtable 0x41F8A8)  +0x14 conditions (buttons), +0x24 actions
//   action "select a row" (vtable 0x41F878)  +0x20 the row
// Up and down are not computed from the list: every row has a trigger for each, naming the row to go to. So the new
// row is a copy of Controller's (its group, text, effects and triggers copied too), one line lower, with
// Controller's "down" and Sound's "up" pointed at it. Its confirm trigger carries a "select" of the row itself,
// which does nothing in the game and is where the settings menu is opened from. The copies live in memory of the
// host's and are taken out of the menu again before the game destroys it.
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <vector>

#include "../common/extras.h"
#include "app/app.h"
#include "core/log.h"
#include "imgui.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

using kernel::R32;
using kernel::W32;

namespace {
constexpr uint32_t kMenuVt = 0x41F4F8, kRowVt = 0x41F90C, kGroupVt = 0x41F814, kTextVt = 0x41F838;
constexpr uint32_t kTriggerVt = 0x41F8A8, kSelectVt = 0x41F878, kSoundVt = 0x41F8FC;
constexpr uint32_t kRowSize = 0xB0, kSmall = 0x40, kActionSize = 0x30;
// the lists that get a row, each known by its rows' entries in its menu text file
struct List_ {
    const char* name;
    std::initializer_list<uint32_t> ids;
    const char* label;  // the new row, below the last
    bool quit;          // it closes the game; else it opens the recomp's settings
    const char* french = nullptr;   // the row in the game's other languages ([game] language); null keeps label
    const char* spanish = nullptr;
};
const List_ kLists[] = {
    {"Options", {1, 45, 3, 4}, "Recomp", false},                  // Sound, Display, Camera, Controller
    {"main menu", {3, 4, 6, 56, 10}, "Quit Game", true, "Quitter le jeu", "Salir del juego"},  // Start New Game, Load Saved Game, Options, Xbox Live, Extra Features
    {"pause menu", {1, 2, 56, 6}, "Quit to Desktop", true, "Quitter vers le bureau", "Salir al escritorio"},  // Continue, Options, Xbox Live, Quit (to the main menu)
};

struct Added {
    uint32_t menu, row, text, action, label;
    bool quit;
    uint32_t rows[3];                       // the menu's own list (begin, end, capacity)
    uint32_t down, down_to, up, up_to;      // the two actions pointed at the new row, and where they pointed
};
std::vector<Added> g_added;

float RF(uint32_t va) { float f; std::memcpy(&f, kernel::g_base + va, 4); return f; }
void WF(uint32_t va, float f) { std::memcpy(kernel::g_base + va, &f, 4); }

uint32_t Copy(uint32_t& at, uint32_t from, uint32_t size) {
    uint32_t to = at;
    std::memcpy(kernel::g_base + to, kernel::g_base + from, size);
    at += (size + 15) & ~15u;
    return to;
}

// a vector's three pointers at `vec`, holding `items`
void List(uint32_t& at, uint32_t vec, const std::vector<uint32_t>& items) {
    uint32_t b = at;
    for (uint32_t v : items) { W32(at, v); at += 4; }
    W32(vec, b);
    W32(vec + 4, at);
    W32(vec + 8, at);
    at = (at + 15) & ~15u;
}

std::vector<uint32_t> Items(uint32_t vec) {
    std::vector<uint32_t> out;
    uint32_t b = R32(vec), e = R32(vec + 4);
    if (b && e >= b && e - b <= 64)
        for (uint32_t p = b; p < e; p += 4) out.push_back(R32(p));
    return out;
}

uint32_t TextOf(uint32_t row) {
    if (!row || R32(row) != kRowVt) return 0;
    uint32_t group = R32(row + 0x9C);
    if (!group || R32(group) != kGroupVt) return 0;
    std::vector<uint32_t> texts = Items(group + 0x0C);
    return texts.size() == 1 && R32(texts[0]) == kTextVt ? texts[0] : 0;
}

// the row's trigger with a "select `target`" action
bool FindSelect(uint32_t row, uint32_t target, uint32_t& trigger, uint32_t& action) {
    for (uint32_t t : Items(row + 0x0C)) {
        if (R32(t) != kTriggerVt) continue;
        for (uint32_t a : Items(t + 0x24))
            if (R32(a) == kSelectVt && R32(a + 0x20) == target) {
                trigger = t;
                action = a;
                return true;
            }
    }
    return false;
}

// a string of the drawing object's that nothing uses: its entries are 64 bytes each, flags first
uint32_t FreeString(uint32_t gao, const std::vector<uint32_t>& taken) {
    uint32_t list = R32(gao + 0x14);
    uint32_t strings = list ? R32(R32(list)) : 0;
    if (!strings) return 0;
    uint32_t count = *(kernel::g_base + strings + 0x0C), entries = R32(strings + 0x20);
    if (!entries) return 0;
    for (uint32_t i = count; i-- > 48;)
        if (!R32(entries + i * 64) && !(R32(entries + i * 64 + 4) >> 16) &&
            std::find(taken.begin(), taken.end(), i) == taken.end())
            return i;
    return 0;
}

void Add(uint32_t menu) {
    if (!menu || R32(menu) != kMenuVt) return;
    for (const Added& a : g_added)
        if (a.menu == menu) return;
    std::vector<uint32_t> rows = Items(menu + 0x28);
    if (std::getenv("POPSOT_MENUS")) {  // tests: each menu's rows as it opens
        LOGR("pop: menu %08X opens, %zu rows", menu, rows.size());
        for (uint32_t r : rows) {
            uint32_t t = TextOf(r);
            LOGR("  row %08X enabled %u text %08X id %u at %.0f,%.0f triggers %zu", r, R32(r + 0x98), t,
                 t ? R32(t + 0x38) : 0, t ? RF(t + 0x1C) : 0, t ? RF(t + 0x20) : 0, Items(r + 0x0C).size());
        }
    }
    // which list this is, by its rows' entries in the menu text file
    const List_* list = nullptr;
    std::vector<uint32_t> texts(rows.size());
    for (const List_& l : kLists) {
        if (rows.size() != l.ids.size()) continue;
        bool same = true;
        for (size_t i = 0; i < rows.size() && same; i++) {
            texts[i] = TextOf(rows[i]);
            same = texts[i] && R32(texts[i] + 0x38) == l.ids.begin()[i];
        }
        if (same) list = &l;
    }
    if (!list) return;
    const size_t n = rows.size();
    // (named for the Options list, where this began: its first row, the one before its last, and its last)
    uint32_t sound = rows[0], camera = rows[n - 2], ctrl = rows[n - 1];
    uint32_t t_down, a_down, t_up, a_up, t_sound, a_sound;
    if (!FindSelect(ctrl, sound, t_down, a_down) || !FindSelect(ctrl, camera, t_up, a_up) ||
        !FindSelect(sound, ctrl, t_sound, a_sound)) {
        LOGR("pop: %s list found, but not its up and down triggers; no %s row", list->name, list->label);
        return;
    }
    // vectors of the row that hold things bound to it: empty in every row seen, and not understood otherwise
    for (uint32_t off : {0x1Cu, 0x2Cu, 0x3Cu, 0x4Cu, 0x7Cu, 0x8Cu})
        if (R32(ctrl + off) != R32(ctrl + off + 4)) return;
    std::vector<uint32_t> taken;  // strings of rows added to other lists that the game has not shown yet
    for (const Added& a : g_added)
        if (R32(a.text + 4) == R32(texts[n - 1] + 4)) taken.push_back(R32(a.text + 8));
    uint32_t index = FreeString(R32(texts[n - 1] + 4), taken);
    if (!index) {
        LOGR("pop: %s list found, but no free string to draw a %s row with", list->name, list->label);
        return;
    }
    uint32_t block = mem::AllocSystem(0x800);
    if (!block) return;
    std::memset(kernel::g_base + block, 0, 0x800);
    // in the language the game itself is in (the console's numbers: 4 French, 5 Spanish)
    const uint32_t language = app::ConsoleLanguage();
    const char* words = language == 4 && list->french ? list->french : language == 5 && list->spanish ? list->spanish : list->label;
    uint32_t label = mem::AllocSystem(32);
    std::memcpy(kernel::g_base + label, words, std::min<size_t>(std::strlen(words), 31) + 1);
    uint32_t at = block;
    uint32_t row = Copy(at, ctrl, kRowSize);
    uint32_t group = Copy(at, R32(ctrl + 0x9C), kSmall);
    uint32_t text = Copy(at, texts[n - 1], kSmall);
    W32(text + 0x08, index);
    WF(text + 0x20, RF(texts[n - 1] + 0x20) * 2 - RF(texts[n - 2] + 0x20));  // one line below the last row
    List(at, group + 0x0C, {text});
    for (uint32_t off = 0x1C; off < 0x34; off += 4) W32(group + off, 0);
    W32(group + 0x34, 0);  // not shown yet: the menu shows it, which is what gives the string its text
    W32(group + 0x38, 0);
    *(kernel::g_base + group + 0x3C) = 0;
    W32(row + 0x9C, group);
    for (uint32_t off : {0x5Cu, 0x6Cu}) {  // the effects of gaining and losing the selection
        std::vector<uint32_t> fx;
        for (uint32_t f : Items(ctrl + off)) {
            uint32_t copy = Copy(at, f, kSmall);
            W32(copy + 0x28, 0);  // what it is bound to: the menu binds it
            W32(copy + 0x2C, 0);
            W32(copy + 0x30, 0);
            fx.push_back(copy);
        }
        List(at, row + off, fx);
    }
    // a trigger of Controller's, copied, with one of its actions replaced
    auto trigger = [&](uint32_t from, uint32_t old_action, uint32_t new_action, bool sounds_only) {
        uint32_t t = Copy(at, from, kActionSize);
        std::vector<uint32_t> actions{new_action};
        for (uint32_t a : Items(from + 0x24))
            if (a != old_action && (!sounds_only || R32(a) == kSoundVt)) actions.push_back(a);
        List(at, t + 0x24, actions);
        return t;
    };
    uint32_t up = Copy(at, a_up, kActionSize);
    W32(up + 0x20, ctrl);
    uint32_t down = Copy(at, a_down, kActionSize);  // to Sound, as Controller's was
    uint32_t action = Copy(at, a_up, kActionSize);
    W32(action + 0x20, row);
    uint32_t t_confirm = 0;
    for (uint32_t t : Items(ctrl + 0x0C))
        if (t != t_up && t != t_down) t_confirm = t;
    std::vector<uint32_t> triggers{trigger(t_up, a_up, up, false), trigger(t_down, a_down, down, false)};
    if (t_confirm) triggers.push_back(trigger(t_confirm, 0, action, true));
    List(at, row + 0x0C, triggers);

    Added a{};
    a.menu = menu, a.row = row, a.text = text, a.action = action, a.label = label, a.quit = list->quit;
    for (int i = 0; i < 3; i++) a.rows[i] = R32(menu + 0x28 + i * 4);
    a.down = a_down, a.down_to = R32(a_down + 0x20), a.up = a_sound, a.up_to = R32(a_sound + 0x20);
    W32(a_down + 0x20, row);
    W32(a_sound + 0x20, row);
    rows.push_back(row);
    List(at, menu + 0x28, rows);
    g_added.push_back(a);
    LOGR("pop: %s row added to the %s list (menu %08X, string %u)", list->label, list->name, menu, index);
}

void Remove(uint32_t menu) {
    for (size_t i = 0; i < g_added.size(); i++) {
        const Added& a = g_added[i];
        if (a.menu != menu) continue;
        for (int k = 0; k < 3; k++) W32(menu + 0x28 + k * 4, a.rows[k]);
        W32(a.down + 0x20, a.down_to);
        W32(a.up + 0x20, a.up_to);
        if (R32(menu + 0x90) == a.row) W32(menu + 0x90, a.up_to);
        g_added.erase(g_added.begin() + i);
        return;
    }
}
}  // namespace

// a menu opens (ecx: the menu)
X86_EXTERN_FUNC(__imp__sub_000194A0);
X86_FUNC(sub_000194A0) {
    Add(ctx.ecx);
    __imp__sub_000194A0(ctx, base);
}

// a menu is destroyed (ecx: the menu)
X86_EXTERN_FUNC(__imp__sub_000192F0);
X86_FUNC(sub_000192F0) {
    Remove(ctx.ecx);
    __imp__sub_000192F0(ctx, base);
}

// a text's string (ecx: the text), from the menu text file
X86_EXTERN_FUNC(__imp__sub_00038760);
X86_FUNC(sub_00038760) {
    for (const Added& a : g_added)
        if (a.text == ctx.ecx) {
            ::kernel::Return(ctx, a.label, 0);
            return;
        }
    __imp__sub_00038760(ctx, base);
}

// the "select a row" action runs (ecx: the action)
X86_EXTERN_FUNC(__imp__sub_00039870);
X86_FUNC(sub_00039870) {
    for (const Added& a : g_added)
        if (a.action == ctx.ecx) {
            if (!a.quit) {
                app::OpenOverlay();
            } else {
                // as the window's close button: the runtime shuts the game down from its window thread
                LOGR("pop: the game's own menu asked to quit");
                logx::Flush();
                PostMessageW(static_cast<HWND>(app::Window()), WM_CLOSE, 0, 0);
                // the game draws nothing more: a frame presented while the window goes was reported as a lost
                // graphics driver. The process ends from the window thread well within this wait.
                Sleep(5000);
            }
        }
    __imp__sub_00039870(ctx, base);
}

namespace pop {
void DebugFrame();  // pop_debug.cpp

// A note for the first seconds of each run: the keys that open the settings menu from anywhere.
void Ui(double) {
    DebugFrame();
    extras::DrawPrompt();
    using clock = std::chrono::steady_clock;
    static const clock::time_point first = clock::now();
    constexpr float kShown = 9.0f, kFade = 1.5f;  // seconds
    float t = std::chrono::duration<float>(clock::now() - first).count();
    if (t > kShown || app::OverlayOpen()) return;
    float alpha = t > kShown - kFade ? (kShown - t) / kFade : 1.0f;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const char* text = "F10  or  Back + Start :  recomp settings";
    float size = vp->Size.y * 0.026f;
    ImFont* font = ImGui::GetFont();
    ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    float pad = size * 0.6f;
    ImVec2 b(vp->Pos.x + vp->Size.x - size * 1.5f, vp->Pos.y + vp->Size.y - size * 1.5f);
    ImVec2 a(b.x - ts.x - 2 * pad, b.y - ts.y - 2 * pad);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, int(150 * alpha)), size * 0.3f);
    dl->AddText(font, size, ImVec2(a.x + pad, a.y + pad), IM_COL32(236, 214, 160, int(255 * alpha)), text);
}
}  // namespace pop
