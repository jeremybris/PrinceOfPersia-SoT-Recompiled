// The in-game menu's look: see menu_look.h. Made to sit with Prince of Persia: The Sands of Time's own menus: words in
// small capitals floating over the dimmed, blue-tinted game, the chosen one in cream and the rest in slate, with no
// frames or plates. Our code (MIT).
#include "app/menu_look.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include "app/menu_fonts.h"

namespace app::look {

namespace {

ImU32 Rgb(int r, int g, int b, float a = 1) { return IM_COL32(r, g, b, int(std::clamp(a, 0.f, 1.f) * 255.f + 0.5f)); }
ImVec4 Rgb4(int r, int g, int b, float a = 1) { return ImVec4(r / 255.f, g / 255.f, b / 255.f, a); }
ImVec2 V(float x, float y) { return ImVec2(x, y); }

// the game's menu colours: cream for the chosen row and the title, slate for the rest, night blue behind
ImU32 Night(float a = 1) { return Rgb(6, 13, 22, a); }
ImU32 Slate(float a = 1) { return Rgb(150, 174, 196, a); }

float g_ascent = 0.8f;  // the heading font's ascent as a share of its size (AddFonts)

// one run of text in the heading font, with the game's soft dark edge under it
float Run(ImDrawList* dl, ImFont* f, float size, ImVec2 p, ImU32 col, const char* b, const char* e, bool draw) {
    const float w = f->CalcTextSizeA(size, FLT_MAX, 0, b, e).x;
    if (draw) {
        p = V(std::round(p.x), std::round(p.y));
        const ImU32 edge = IM_COL32(0, 6, 12, (col >> IM_COL32_A_SHIFT) * 170 / 255);
        dl->AddText(f, size, V(p.x + size * 0.05f, p.y + size * 0.06f), edge, b, e);
        dl->AddText(f, size, p, col, b, e);
    }
    return w;
}

void Diamond(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
    ImVec2 p[4] = {V(c.x, c.y - r), V(c.x + r, c.y), V(c.x, c.y + r), V(c.x - r, c.y)};
    dl->AddConvexPolyFilled(p, 4, col);
}

ImVec2 TextAt(ImDrawList* dl, ImFont* f, float size, ImVec2 p, ImU32 col, const char* text, float wrap = 0, bool shadow = true) {
    ImVec2 s = f->CalcTextSizeA(size, FLT_MAX, wrap, text);
    p = V(std::round(p.x), std::round(p.y));
    if (shadow) dl->AddText(f, size, V(p.x + size * 0.05f, p.y + size * 0.07f), IM_COL32(0, 6, 12, 170), text, nullptr, wrap);
    dl->AddText(f, size, p, col, text, nullptr, wrap);
    return s;
}

// a controller button or a key, as a small picture; its width (draw false: only measured)
float Glyph(ImDrawList* dl, const Look& L, ImVec2 left_mid, float h, const std::string& name, bool draw = true) {
    ImFont* f = L.fonts.body;
    const float fs = h * 0.50f;
    const bool face = name.size() == 1 && std::strchr("ABXY", name[0]);
    if (face) {
        if (!draw) return h;
        const float r = h * 0.5f;
        const ImVec2 c(left_mid.x + r, left_mid.y);
        // the console's button colours, as the game's own hints show them
        ImU32 k = name[0] == 'A' ? Rgb(98, 160, 52) : name[0] == 'B' ? Rgb(190, 52, 44) : name[0] == 'X' ? Rgb(48, 104, 180) : Rgb(204, 166, 44);
        dl->AddCircleFilled(V(c.x + L.u, c.y + 1.5f * L.u), r, IM_COL32(0, 0, 0, 140), 28);
        dl->AddCircleFilled(c, r, k, 28);
        dl->AddCircle(c, r - L.u, Rgb(255, 255, 255, 0.30f), 28, std::max(1.f, L.u));
        ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, name.c_str());
        dl->AddText(f, fs, V(std::round(c.x - ts.x * 0.5f), std::round(c.y - ts.y * 0.52f)), IM_COL32(250, 246, 226, 255), name.c_str());
        return h;
    }
    ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, name.c_str());
    const float w = std::max(h * 1.1f, ts.x + h * 0.7f);
    if (!draw) return w;
    const ImVec2 a(left_mid.x, left_mid.y - h * 0.5f), b(left_mid.x + w, left_mid.y + h * 0.5f);
    const float r = h * 0.22f;
    dl->AddRectFilled(a, b, Night(0.55f), r);
    dl->AddRect(a, b, Slate(0.8f), r, 0, std::max(1.f, L.u));
    dl->AddText(f, fs, V(std::round(a.x + (w - ts.x) * 0.5f), std::round(left_mid.y - ts.y * 0.52f)), Text(), name.c_str());
    return w;
}

}  // namespace

// (the names are the launcher's: here Gold is the slate of the game's unchosen words, GoldLight its cream)
ImU32 Gold(float a) { return Slate(a); }
ImU32 GoldLight(float a) { return Rgb(236, 226, 180, a); }
ImU32 Text(float a) { return Rgb(236, 226, 180, a); }
ImU32 Dim(float a) { return Rgb(176, 194, 210, a); }

ImVec2 Caps(ImDrawList* dl, const Look& L, float size, ImVec2 p, ImU32 col, const char* text, float max_w, bool draw) {
    ImFont* f = L.fonts.head;
    if (!text) return V(0, size);
    const size_t n = std::strlen(text);
    for (int pass = max_w > 0 ? 0 : 1; pass < 2; pass++) {
        const float small = size * 0.78f, drop = (size - small) * g_ascent;
        float x = p.x;
        size_t i = 0;
        while (i < n) {
            const bool low = text[i] >= 'a' && text[i] <= 'z';
            size_t e = i;
            while (e < n && (text[e] >= 'a' && text[e] <= 'z') == low) e++;
            if (low) {
                char up[96];
                const size_t len = std::min(e - i, sizeof(up));
                for (size_t k = 0; k < len; k++) up[k] = char(text[i + k] - 32);
                x += Run(dl, f, small, V(x, p.y + drop), col, up, up + len, draw && pass == 1);
            } else {
                x += Run(dl, f, size, V(x, p.y), col, text + i, text + e, draw && pass == 1);
            }
            i = e;
        }
        // too long for its place: measured first, then drawn smaller
        if (pass == 0 && x - p.x > max_w) size = std::max(size * 0.55f, size * max_w / (x - p.x));
        if (pass == 1) return V(x - p.x, size);
    }
    return V(0, size);
}

Fonts AddFonts(ImFontAtlas* atlas, ImFont* fallback) {
    Fonts f;
    ImFontConfig c;
    c.FontDataOwnedByAtlas = false;  // the data is static (menu_fonts.h)
    c.OversampleH = 2;
    // the headings: Papyrus where Windows has it (the nearest to the game's own lettering), else Cinzel Decorative
    {
        const char* win = std::getenv("WINDIR");
        std::filesystem::path papyrus = std::filesystem::path(win ? win : "C:\\Windows") / "Fonts" / "PAPYRUS.TTF";
        std::error_code ec;
        if (std::filesystem::exists(papyrus, ec)) {
            ImFontConfig pc;
            pc.OversampleH = 2;
            f.head = atlas->AddFontFromFileTTF(papyrus.string().c_str(), 32.f, &pc);
        }
    }
    if (!f.head) f.head = atlas->AddFontFromMemoryTTF((void*)menu_font_cinzel, int(sizeof menu_font_cinzel), 32.f, &c);
    f.title = f.head;
    // the text: the digits first (EB Garamond's plain figures: IM Fell's old-style 1 and 0 read as I and o in "100"
    // or "Player 1"), then IM Fell English merged in for everything else (the first font to have a letter keeps it)
    static const ImWchar kDigits[] = {0x0025, 0x0025, 0x0030, 0x0039, 0};
    ImFontConfig dc = c;
    dc.GlyphRanges = kDigits;
    f.body = atlas->AddFontFromMemoryTTF((void*)menu_font_digits, int(sizeof menu_font_digits), 32.f, &dc);
    if (f.body) {
        ImFontConfig mc = c;
        mc.MergeMode = true;
        mc.DstFont = f.body;
        atlas->AddFontFromMemoryTTF((void*)menu_font_garamond, int(sizeof menu_font_garamond), 32.f, &mc);
    } else {
        f.body = atlas->AddFontFromMemoryTTF((void*)menu_font_garamond, int(sizeof menu_font_garamond), 32.f, &c);
    }
    // letters these fonts don't have (Cinzel has no Cyrillic, say): from the menu's earlier font, merged in behind
    if (fallback && fallback->Sources.Size) {
        for (ImFont* to : {f.head, f.body}) {
            if (!to) continue;
            const ImFontConfig* src = fallback->Sources[0];
            ImFontConfig m;
            m.FontData = src->FontData;
            m.FontDataSize = src->FontDataSize;
            m.GlyphRanges = src->GlyphRanges;
            m.OversampleH = 2;
            m.MergeMode = true;
            m.DstFont = to;
            m.FontDataOwnedByAtlas = false;
            atlas->AddFont(&m);
        }
    }
    if (!f.head) f.head = fallback;
    if (!f.title) f.title = f.head;
    if (!f.body) f.body = fallback;
    return f;
}

Look MakeLook(ImVec2 display, const Fonts& fonts, bool pad) {
    Look L;
    L.display = display;
    L.u = std::max(0.5f, display.y / 1080.f);
    const float w = std::min(display.x, display.y * 16.f / 9.f);
    L.c0 = V(std::floor((display.x - w) * 0.5f), 0.f);
    L.c1 = V(L.c0.x + w, display.y);
    L.pad = pad;
    L.fonts = fonts;
    if (fonts.head)
        if (ImFontBaked* b = fonts.head->GetFontBaked(32.f); b && b->Size > 0) g_ascent = std::clamp(b->Ascent / b->Size, 0.5f, 1.0f);
    return L;
}

void PushStyle(const Look& L) {
    const float u = L.u;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, V(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, V(14 * u, 8 * u));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, V(10 * u, 6 * u));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 2 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 2 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, 2 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, std::max(1.f, u));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 8 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, 18 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, Rgb4(14, 24, 36, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, Rgb4(236, 226, 180));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, Rgb4(150, 174, 196));
    ImGui::PushStyleColor(ImGuiCol_Border, Rgb4(104, 126, 146, 0.45f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, Rgb4(34, 50, 68, 0.85f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, Rgb4(40, 58, 76, 0.55f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, Rgb4(52, 72, 92, 0.70f));
    ImGui::PushStyleColor(ImGuiCol_Button, Rgb4(6, 13, 22, 0.40f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Rgb4(40, 58, 76, 0.55f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Rgb4(52, 72, 92, 0.70f));
    ImGui::PushStyleColor(ImGuiCol_CheckMark, Rgb4(236, 226, 180));
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, Rgb4(200, 192, 154));
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, Rgb4(236, 226, 180));
    ImGui::PushStyleColor(ImGuiCol_Header, Rgb4(52, 72, 92, 0.55f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, Rgb4(70, 94, 116, 0.70f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, Rgb4(88, 112, 136, 0.85f));
    ImGui::PushStyleColor(ImGuiCol_Separator, Rgb4(104, 126, 146, 0.35f));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, Rgb4(70, 90, 108, 0.7f));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, Rgb4(104, 126, 146));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, Rgb4(236, 226, 180));
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));  // the rows and buttons show focus themselves
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ImVec4(0, 0.02f, 0.05f, 0.55f));
}
void PopStyle() {
    ImGui::PopStyleColor(25);
    ImGui::PopStyleVar(13);
}

void Backdrop(ImDrawList* dl, const Look& L) {
    const ImVec2 d = L.display;
    dl->PushClipRectFullScreen();
    // the game stays in sight behind a night-blue haze, as behind its own pause menu: deeper at the top and bottom
    const ImU32 edge = Night(0.98f), mid = Night(0.95f);
    dl->AddRectFilledMultiColor(V(0, 0), V(d.x, d.y * 0.25f), edge, edge, mid, mid);
    dl->AddRectFilled(V(0, d.y * 0.25f), V(d.x, d.y * 0.75f), mid);
    dl->AddRectFilledMultiColor(V(0, d.y * 0.75f), V(d.x, d.y), mid, mid, edge, edge);
    dl->PopClipRect();
}

void ElfRule(ImDrawList*, const Look&, float, float, float) {}  // (the game's menus have no rules)

float Header(ImDrawList* dl, const Look& L, const char*, const char* right) {
    const float u = L.u, x = L.c0.x + 64 * u, x1 = L.c1.x - 64 * u, y = 34 * u;
    const float ts = 56 * u;
    // the menu's name where the game's own menus have theirs ("Options")
    Caps(dl, L, ts, V(x + 22 * u, y), GoldLight(0.92f), "Recomp");
    if (right && *right) {
        const float rs = 26 * u;
        const ImVec2 s = Caps(dl, L, rs, V(0, 0), 0, right, 0, false);
        Caps(dl, L, rs, V(x1 - s.x, y + ts * 0.5f), Dim(0.85f), right);
    }
    return y + ts * 1.1f;
}

void Panel(ImDrawList* dl, ImVec2 a, ImVec2 b, const Look& L) {
    // no frame: only a little more night behind the words, fading at the edges
    dl->AddRectFilled(a, b, Rgb(20, 32, 46, 0.55f), 10 * L.u);
}

float Heading(ImDrawList* dl, const Look& L, ImVec2 p, const char* text, float size, float max_w) {
    const float s = L.px(size * 1.5f);
    const ImVec2 d = Caps(dl, L, s, p, GoldLight(), text, max_w);
    return d.y * 1.3f;
}

int Tabs(const Look& L, ImVec2 a, ImVec2 b, const std::vector<std::string>& names, int current, const char* prev,
         const char* next) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float u = L.u, h = b.y - a.y, gh = h * 0.58f, gap = 46 * u, fs = 40 * u;
    const int n = int(names.size());
    if (!n) return -1;
    // the pages as words in a row, the open one in cream; the keys that step through them at each end
    float x = a.x + 22 * u;
    if (prev && *prev) x += Glyph(dl, L, V(x, (a.y + b.y) * 0.5f), gh, prev) + 26 * u;
    int clicked = -1;
    for (int i = 0; i < n; ++i) {
        const char* name = names[size_t(i)].c_str();
        const ImVec2 ts = Caps(dl, L, fs, V(0, 0), 0, name, 0, false);
        const ImVec2 ta(std::round(x - 8 * u), a.y), tb(std::round(x + ts.x + 8 * u), b.y);
        ImGui::SetCursorScreenPos(ta);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##tab", V(tb.x - ta.x, tb.y - ta.y))) clicked = i;
        const bool hov = ImGui::IsItemHovered(), sel = i == current;
        ImGui::PopID();
        Caps(dl, L, fs, V(x, a.y + (h - fs) * 0.5f), sel ? GoldLight() : hov ? Dim() : Gold(0.85f), name);
        x += ts.x + gap;
    }
    if (next && *next) Glyph(dl, L, V(x - gap + 26 * u, (a.y + b.y) * 0.5f), gh, next);
    return clicked;
}

bool Button(const Look& L, const char* label, ImVec2 size, bool primary) {
    ImGui::PushID(label);
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton("##b", size, ImGuiButtonFlags_EnableNav);
    const bool hov = ImGui::IsItemHovered() || (ImGui::IsItemFocused() && GImGui->NavCursorVisible);
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float u = L.u, fs = std::min(40 * u, size.y * 0.62f);
    const char* end = ImGui::FindRenderedTextEnd(label);
    std::string text(label, end);
    // a word like the game's menu rows: cream when the cursor is on it, slate otherwise
    Caps(dl, L, fs, V(a.x + 14 * u, a.y + (size.y - fs) * 0.5f), hov ? GoldLight() : primary ? Dim() : Gold(0.85f), text.c_str(),
         size.x - 20 * u);
    return pressed;
}

bool Toggle(const Look& L, const char* id, bool* v, ImVec2 size) {
    const float u = L.u, fs = 34 * u;
    const char* word = *v ? "On" : "Off";
    const float w = std::min(size.x, Caps(nullptr, L, fs, V(0, 0), 0, "Off", 0, false).x + 28 * u);
    const ImVec2 c = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(V(c.x + size.x - w, c.y));
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, V(w, size.y), ImGuiButtonFlags_EnableNav);
    if (clicked) *v = !*v;
    const bool hov = ImGui::IsItemHovered() || (ImGui::IsItemFocused() && GImGui->NavCursorVisible);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // the word alone, right-aligned: On in cream, Off in slate
    const ImVec2 ws = Caps(dl, L, fs, V(0, 0), 0, word, 0, false);
    Caps(dl, L, fs, V(a.x + w - ws.x - 14 * u, a.y + (size.y - fs) * 0.5f), *v ? GoldLight() : hov ? Dim() : Gold(0.9f), word);
    return clicked;
}

void Hints(ImDrawList* dl, const Look& L, const std::vector<Hint>& hints) {
    // along the bottom from the left, where the game's own "Select" and "Go back" are
    const float u = L.u, gh = 38 * u, y = L.display.y - 40 * u - gh * 0.5f, gap = 36 * u, fs = 30 * u;
    float x = L.c0.x + 86 * u;
    for (const Hint& h : hints) {
        x += Glyph(dl, L, V(x, y), gh, h.glyph) + 12 * u;
        x += Caps(dl, L, fs, V(x, y - fs * 0.52f), GoldLight(0.95f), h.label.c_str()).x + gap;
    }
}

}  // namespace app::look

namespace app::look {
// the heading, text and digit faces as TrueType data, for the online co-op window (netplay_window.cpp), which draws with GDI
void FontData(const unsigned char*& head, size_t& head_size, const unsigned char*& body, size_t& body_size,
              const unsigned char*& digits, size_t& digits_size) {
    digits = menu_font_digits;  // EB Garamond's plain figures (IM Fell's old-style 1 reads as I in an address)
    digits_size = sizeof(menu_font_digits);
    head = menu_font_cinzel;
    head_size = sizeof(menu_font_cinzel);
    body = menu_font_garamond;
    body_size = sizeof(menu_font_garamond);
}
}  // namespace app::look
