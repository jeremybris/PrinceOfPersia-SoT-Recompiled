// Linux host: the window, its events and the program's start, on SDL3. The Windows one is app/main.cpp; what the two
// share (settings, the in-game menu, the keyboard's bindings, the game files) is the same code, fed here with the
// window messages and key codes it was written for.
#include <windows.h>  // posix/compat: the Win32 names the shared code uses

#include <dlfcn.h>
#include <execinfo.h>
#include <signal.h>
#include <sys/ucontext.h>
#include <sys/utsname.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <thread>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <imgui.h>
#include <backends/imgui_impl_sdl3.h>

#include "app/app.h"
#include "core/diag.h"
#include "core/input.h"
#include "core/log.h"
#include "gpu/backend.h"
#include "image_symbols.h"
#include "kernel/kernel.h"
#include "posix/host.h"
#include "xdk/netplay.h"

namespace dsound {
void LogSnapshot();
}

namespace {

SDL_Window* g_window = nullptr;
int g_argc = 0;
char** g_argv = nullptr;
std::atomic<bool> g_keys[256];
std::atomic<int> g_mouse_x{0}, g_mouse_y{0};
std::atomic<uint32_t> g_desktop_w{1280}, g_desktop_h{720};
std::atomic<bool> g_quit{false};

std::string Narrow(const wchar_t* w) {
    std::string out;
    for (; w && *w; w++) {
        uint32_t c = uint32_t(*w);
        if (c < 0x80) out += char(c);
        else if (c < 0x800) out += char(0xC0 | c >> 6), out += char(0x80 | (c & 0x3F));
        else if (c < 0x10000) out += char(0xE0 | c >> 12), out += char(0x80 | ((c >> 6) & 0x3F)), out += char(0x80 | (c & 0x3F));
        else out += char(0xF0 | c >> 18), out += char(0x80 | ((c >> 12) & 0x3F)), out += char(0x80 | ((c >> 6) & 0x3F)), out += char(0x80 | (c & 0x3F));
    }
    return out;
}

// the Windows virtual-key code of a key by its place on the keyboard (core/keys.h names them so), 0 for none
uint8_t VkOf(SDL_Scancode sc) {
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) return uint8_t('A' + (sc - SDL_SCANCODE_A));
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return uint8_t('1' + (sc - SDL_SCANCODE_1));
    if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F12) return uint8_t(0x70 + (sc - SDL_SCANCODE_F1));
    if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9) return uint8_t(0x61 + (sc - SDL_SCANCODE_KP_1));
    switch (sc) {
        case SDL_SCANCODE_0: return '0';
        case SDL_SCANCODE_KP_0: return 0x60;
        case SDL_SCANCODE_SPACE: return 0x20;
        case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return 0x0D;
        case SDL_SCANCODE_ESCAPE: return 0x1B;
        case SDL_SCANCODE_TAB: return 0x09;
        case SDL_SCANCODE_BACKSPACE: return 0x08;
        case SDL_SCANCODE_CAPSLOCK: return 0x14;
        case SDL_SCANCODE_LSHIFT: return 0xA0;
        case SDL_SCANCODE_RSHIFT: return 0xA1;
        case SDL_SCANCODE_LCTRL: return 0xA2;
        case SDL_SCANCODE_RCTRL: return 0xA3;
        case SDL_SCANCODE_LALT: return 0xA4;
        case SDL_SCANCODE_RALT: return 0xA5;
        case SDL_SCANCODE_UP: return 0x26;
        case SDL_SCANCODE_DOWN: return 0x28;
        case SDL_SCANCODE_LEFT: return 0x25;
        case SDL_SCANCODE_RIGHT: return 0x27;
        case SDL_SCANCODE_INSERT: return 0x2D;
        case SDL_SCANCODE_DELETE: return 0x2E;
        case SDL_SCANCODE_HOME: return 0x24;
        case SDL_SCANCODE_END: return 0x23;
        case SDL_SCANCODE_PAGEUP: return 0x21;
        case SDL_SCANCODE_PAGEDOWN: return 0x22;
        case SDL_SCANCODE_KP_MULTIPLY: return 0x6A;
        case SDL_SCANCODE_KP_PLUS: return 0x6B;
        case SDL_SCANCODE_KP_MINUS: return 0x6D;
        case SDL_SCANCODE_KP_PERIOD: return 0x6E;
        case SDL_SCANCODE_KP_DIVIDE: return 0x6F;
        case SDL_SCANCODE_MINUS: return 0xBD;
        case SDL_SCANCODE_EQUALS: return 0xBB;
        case SDL_SCANCODE_COMMA: return 0xBC;
        case SDL_SCANCODE_PERIOD: return 0xBE;
        case SDL_SCANCODE_SLASH: return 0xBF;
        case SDL_SCANCODE_SEMICOLON: return 0xBA;
        case SDL_SCANCODE_APOSTROPHE: return 0xDE;
        case SDL_SCANCODE_GRAVE: return 0xC0;
        case SDL_SCANCODE_LEFTBRACKET: return 0xDB;
        case SDL_SCANCODE_BACKSLASH: return 0xDC;
        case SDL_SCANCODE_RIGHTBRACKET: return 0xDD;
        default: return 0;
    }
}

void ReadDesktop() {
    SDL_DisplayID d = g_window ? SDL_GetDisplayForWindow(g_window) : SDL_GetPrimaryDisplay();
    if (!d) d = SDL_GetPrimaryDisplay();
    if (const SDL_DisplayMode* m = SDL_GetDesktopDisplayMode(d)) {
        float density = m->pixel_density > 0 ? m->pixel_density : 1.0f;
        g_desktop_w = uint32_t(float(m->w) * density + 0.5f);
        g_desktop_h = uint32_t(float(m->h) * density + 0.5f);
    }
}

// the window as [display] asks: a window of the output size, the whole screen without a border, or the screen
// switched to the size and refresh rate asked for
void ApplyDisplay() {
    const app::Settings& s = app::Get();
    SDL_DisplayID d = SDL_GetDisplayForWindow(g_window);
    if (!d) d = SDL_GetPrimaryDisplay();
    app::Mode out = app::Output();
    if (s.display_mode == app::DisplayMode::Windowed) {
        float density = SDL_GetWindowPixelDensity(g_window);
        if (density <= 0) density = 1.0f;
        SDL_SetWindowFullscreen(g_window, false);
        SDL_SetWindowBordered(g_window, true);
        SDL_SetWindowSize(g_window, int(float(out.width) / density + 0.5f), int(float(out.height) / density + 0.5f));
        SDL_SetWindowPosition(g_window, SDL_WINDOWPOS_CENTERED_DISPLAY(d), SDL_WINDOWPOS_CENTERED_DISPLAY(d));
        return;
    }
    SDL_DisplayMode mode{};
    bool own = s.display_mode == app::DisplayMode::Fullscreen && s.width && s.height &&
               SDL_GetClosestFullscreenDisplayMode(d, int(s.width), int(s.height), float(s.refresh), true, &mode);
    // gamescope (the Steam Deck's Game Mode) scales the game itself: the screen's own mode is kept there
    if (std::getenv("GAMESCOPE_WAYLAND_DISPLAY")) own = false;
    SDL_SetWindowFullscreenMode(g_window, own ? &mode : nullptr);
    SDL_SetWindowFullscreen(g_window, true);
    if (own) LOGR("display: %dx%d at %.0f Hz", mode.w, mode.h, double(mode.refresh_rate));
}

void CrashHandler(int sig, siginfo_t* info, void* uctx) {
    static std::atomic<bool> once{false};
    if (!once.exchange(true)) {
        kernel::Thread* t = kernel::Current();
        LOGE("signal %d (%s) at address %p%s", sig, strsignal(sig), info ? info->si_addr : nullptr, t ? "" : ", not on a game thread");
        if (t && t->ctx) {
            if (info && (sig == SIGSEGV || sig == SIGBUS)) {
                uint64_t va = uint64_t(reinterpret_cast<uintptr_t>(info->si_addr));
                uint64_t g = uint64_t(reinterpret_cast<uintptr_t>(kernel::g_base));
                LOGE("  guest thread %X, guest address %08llX", t->id, (unsigned long long)(va - g));
            }
            kernel::LogGuestStack(*t->ctx, 256);
            if (app::g_crash_note) app::g_crash_note(t->id);
        }
#if defined(__x86_64__)
        if (uctx) {   // the processor's registers where it stopped, and the instruction's bytes
            const greg_t* r = static_cast<ucontext_t*>(uctx)->uc_mcontext.gregs;
            Dl_info di{};
            uintptr_t rip = uintptr_t(r[REG_RIP]);
            uintptr_t off = dladdr(reinterpret_cast<void*>(rip), &di) && di.dli_fbase ? rip - uintptr_t(di.dli_fbase) : rip;
            LOGE("  rip +0x%llX rsp %llX rax %llX rbx %llX rcx %llX rdx %llX rsi %llX rdi %llX rbp %llX", (unsigned long long)off,
                 (unsigned long long)r[REG_RSP], (unsigned long long)r[REG_RAX], (unsigned long long)r[REG_RBX],
                 (unsigned long long)r[REG_RCX], (unsigned long long)r[REG_RDX], (unsigned long long)r[REG_RSI],
                 (unsigned long long)r[REG_RDI], (unsigned long long)r[REG_RBP]);
            LOGE("  r8 %llX r9 %llX r10 %llX r11 %llX r12 %llX r13 %llX r14 %llX r15 %llX", (unsigned long long)r[REG_R8],
                 (unsigned long long)r[REG_R9], (unsigned long long)r[REG_R10], (unsigned long long)r[REG_R11],
                 (unsigned long long)r[REG_R12], (unsigned long long)r[REG_R13], (unsigned long long)r[REG_R14],
                 (unsigned long long)r[REG_R15]);
        }
#else
        (void)uctx;
#endif
        // the program's own stack: each return address as an offset into its file, for addr2line
        void* stack[40];
        int n = backtrace(stack, 40);
        for (int i = 0; i < n; i++) {
            Dl_info di{};
            if (dladdr(stack[i], &di) && di.dli_fname) {
                const char* slash = std::strrchr(di.dli_fname, '/');
                LOGE("  host %2d: %s+0x%llX %s", i, slash ? slash + 1 : di.dli_fname,
                     (unsigned long long)(uintptr_t(stack[i]) - uintptr_t(di.dli_fbase)), di.dli_sname ? di.dli_sname : "");
            } else {
                LOGE("  host %2d: %p", i, stack[i]);
            }
        }
        logx::Flush();
    }
    signal(sig, SIG_DFL);  // the system's own handling next: a core dump where they are kept
    raise(sig);
}

// one window message to the shared handlers, in the Windows order: the menu, then the game
bool Message(uint32_t msg, uintptr_t wp, intptr_t lp) {
    intptr_t result = 0;
    if (app::OverlayMessage(g_window, msg, wp, lp, &result)) return true;
    if (app::kGame.message && app::kGame.message(g_window, msg, wp, lp, &result)) return true;
    return false;
}

}  // namespace

// ---- the Win32 names of posix/compat/windows.h ----

short GetAsyncKeyState(int vk) {
    auto down = [](int v) { return v > 0 && v < 256 && g_keys[v].load(); };
    bool d = vk == VK_SHIFT ? down(VK_LSHIFT) || down(VK_RSHIFT)
             : vk == VK_CONTROL ? down(VK_LCONTROL) || down(VK_RCONTROL)
             : vk == VK_MENU ? down(VK_LMENU) || down(VK_RMENU)
             : down(vk);
    return d ? short(0x8000) : short(0);
}
HWND GetForegroundWindow() { return app::Focused() ? static_cast<HWND>(g_window) : nullptr; }
BOOL GetCursorPos(POINT* p) {
    p->x = g_mouse_x.load();
    p->y = g_mouse_y.load();
    return TRUE;
}
BOOL GetClientRect(HWND, RECT* r) {
    int w = 0, h = 0;
    if (!g_window || !SDL_GetWindowSizeInPixels(g_window, &w, &h)) return FALSE;
    *r = {0, 0, w, h};
    return TRUE;
}
BOOL IsWindow(HWND w) { return w && w == g_window && !g_quit.load(); }
BOOL PostMessageW(HWND, UINT msg, WPARAM, LPARAM) {
    if (msg != WM_CLOSE) return FALSE;
    SDL_Event e{};
    e.type = SDL_EVENT_QUIT;
    return SDL_PushEvent(&e);
}
int MessageBoxW(HWND, const wchar_t* text, const wchar_t* title, UINT flags) {
    SDL_MessageBoxFlags f = (flags & 0xF0) == MB_ICONERROR ? SDL_MESSAGEBOX_ERROR
                            : (flags & 0xF0) == MB_ICONWARNING ? SDL_MESSAGEBOX_WARNING : SDL_MESSAGEBOX_INFORMATION;
    std::string t = Narrow(text), c = Narrow(title);
    std::fprintf(stderr, "%s: %s\n", c.c_str(), t.c_str());
    if (!SDL_WasInit(SDL_INIT_VIDEO)) return (flags & 0xF) == MB_YESNO ? IDNO : IDOK;
    if ((flags & 0xF) == MB_YESNO) {
        // No is the Enter and Esc answer, as the callers ask (MB_DEFBUTTON2)
        const SDL_MessageBoxButtonData buttons[] = {
            {0, IDYES, "Yes"},
            {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, IDNO, "No"}};
        SDL_MessageBoxData box{f, nullptr, c.c_str(), t.c_str(), 2, buttons, nullptr};
        int hit = IDNO;
        return SDL_ShowMessageBox(&box, &hit) ? hit : IDNO;
    }
    SDL_ShowSimpleMessageBox(f, c.c_str(), t.c_str(), nullptr);
    return IDOK;
}
int WideCharToMultiByte(UINT, DWORD, const wchar_t* in, int in_len, char* out, int out_len, const char*, BOOL*) {
    std::wstring w = in_len < 0 ? std::wstring(in) : std::wstring(in, size_t(in_len));
    std::string s = Narrow(w.c_str());
    if (in_len < 0) s.push_back('\0');
    if (!out || out_len <= 0) return int(s.size());
    int n = std::min(int(s.size()), out_len);
    std::memcpy(out, s.data(), size_t(n));
    return n;
}
int MultiByteToWideChar(UINT, DWORD, const char* in, int in_len, wchar_t* out, int out_len) {
    std::string s = in_len < 0 ? std::string(in) : std::string(in, size_t(in_len));
    std::wstring w;
    for (size_t i = 0; i < s.size();) {
        uint8_t c = uint8_t(s[i]);
        int more = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
        uint32_t cp = more == 0 ? c : more == 1 ? c & 0x1F : more == 2 ? c & 0x0F : c & 0x07;
        i++;
        for (; more > 0 && i < s.size(); more--, i++) cp = cp << 6 | (uint8_t(s[i]) & 0x3F);
        w.push_back(wchar_t(cp));
    }
    if (in_len < 0) w.push_back(L'\0');
    if (!out || out_len <= 0) return int(w.size());
    int n = std::min(int(w.size()), out_len);
    std::wmemcpy(out, w.data(), size_t(n));
    return n;
}

// ---- what the shared runtime asks of the window ----

namespace app::posix {

const char* const* VulkanExtensions(uint32_t* count) { return SDL_Vulkan_GetInstanceExtensions(count); }

bool CreateSurface(void* instance, uint64_t* surface) {
    VkSurfaceKHR s = 0;
    if (!g_window || !SDL_Vulkan_CreateSurface(g_window, static_cast<VkInstance>(instance), nullptr, &s)) {
        LOGE("vulkan: SDL made no surface for the window: %s", SDL_GetError());
        return false;
    }
    *surface = uint64_t(s);
    return true;
}

void UiNewFrame() {
    ImGui_ImplSDL3_NewFrame();
    // the menu reads the controllers itself (app/overlay.cpp); the SDL backend, told to use none, clears this
    ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_HasGamepad;
}

void DesktopMode(uint32_t& width, uint32_t& height) {
    width = g_desktop_w.load();
    height = g_desktop_h.load();
}

}  // namespace app::posix

// ---- the app side main.cpp has on Windows ----

namespace app {

std::atomic<int64_t> g_snapshot_ms{0};
static std::atomic<int> g_snapshot_level{-1};

// \: a screenshot, a frame capture and a block in the log of where the game is
void Snapshot() {
    int64_t now = int64_t(GetTickCount64());
    if (now - g_snapshot_ms.load() < 1000) return;
    g_snapshot_ms = now;
    {
        std::lock_guard<std::mutex> l(gpu::g_snapshot_m);
        gpu::g_snapshot_dir.clear();
        gpu::g_snapshot_recent_dir.clear();
    }
    std::filesystem::path dir = gpu::NewCaptureDir();
    std::error_code ec;
    std::filesystem::copy_file(SettingsFile(), dir / "settings.toml", std::filesystem::copy_options::overwrite_existing, ec);
    {
        std::lock_guard<std::mutex> l(gpu::g_snapshot_m);
        gpu::g_snapshot_dir = dir;
        gpu::g_snapshot_recent_dir = dir;
    }
    int was = -1;
    if (g_snapshot_level.compare_exchange_strong(was, logx::GetLevel())) logx::SetLevel(2);
    gpu::g_snapshot_frames = 3;
    gpu::g_capture = true;
    const Settings& s = Get();
    static int n = 0;
    LOGR("==== snapshot %d (\\ pressed) ====", ++n);
    LOGR("  %s; frame %u, %.0f fps (cap %u), speed %ux", kGame.version ? kGame.version : "", gpu::g_backend_presents.load(),
         double(gpu::g_backend_fps.load()), s.fps_cap, kernel::Speed());
    RECT rc{};
    GetClientRect(g_window, &rc);
    LOGR("  window %dx%d; renderer Vulkan, render %u%%, widescreen %s, vsync %s%s", rc.right, rc.bottom, s.render_percent,
         s.widescreen ? "on" : "off", s.vsync ? "on" : "off", gpu::g_movie ? "; a movie is playing" : "");
    auto files = kernel::RecentFiles();
    LOGR("  the last %zu files the game opened (oldest first):", files.size());
    for (auto& f : files) LOGR("    %s", f.c_str());
    kernel::LogThreadStacks(32);
    {
        std::vector<float> ft = gpu::RecentFrameTimes();
        if (FILE* f = std::fopen((dir / "frame times.csv").c_str(), "w")) {
            std::fprintf(f, "frame,ms\n");
            for (size_t i = 0; i < ft.size(); i++) std::fprintf(f, "%zu,%.3f\n", i, double(ft[i]));
            std::fclose(f);
        }
    }
    input::LogSnapshot();
    dsound::LogSnapshot();
    LOGR("  saved to %s (with the frame capture, frame times and the settings)", dir.string().c_str());
    LOGR("==== snapshot %d: the next frames are logged in full ====", n);
    logx::Flush();
}

void SnapshotDone() {
    int was = g_snapshot_level.exchange(-1);
    if (was >= 0) logx::SetLevel(was);
    LOGR("==== snapshot: full logging off again ====");
}

std::filesystem::path ExeDir() {
    static const std::filesystem::path dir = [] {
        std::error_code ec;
        std::filesystem::path p = std::filesystem::read_symlink("/proc/self/exe", ec);
        return ec ? std::filesystem::current_path() : p.parent_path();
    }();
    return dir;
}

const CommandLine& Args() {
    static const CommandLine c = [] {
        CommandLine c;
        for (int i = 1; i < g_argc; i++) {
            std::string a = g_argv[i];
            auto next = [&]() -> std::filesystem::path { return i + 1 < g_argc ? std::filesystem::path(g_argv[++i]) : std::filesystem::path(); };
            if (a == "--game") c.game = next();
            else if (a == "--config") c.config = next();
            else if (a == "--textures") c.textures = next();
            else if (a == "--log") c.log = next();
            else if (a == "--saves") c.saves = next();
            else if (a == "--shader-cache") c.shader_cache = next();
            else if (a == "--screenshots") c.screenshots = next();
            else if (a == "--data") c.data = next();
            else if (a == "--instance") c.instance = std::max(0, std::min(8, std::atoi(next().c_str())));
            else if (a == "--no-dialogs") c.no_dialogs = true;
            else if (a == "--any-release") c.any_release = true;
            else if (a == "--launcher") c.launcher = true;
            else if (a == "--version") c.version = true;
            else if (a == "--describe-settings") c.describe = true;
        }
        // one data folder for everything the game writes (--data, or RECOMPLAUNCHER_DATA as RecompLauncher sets it)
        if (c.data.empty())
            if (const char* env = std::getenv("RECOMPLAUNCHER_DATA"); env && *env) c.data = env;
        if (!c.data.empty()) {
            auto fill = [&](std::filesystem::path& p, const std::filesystem::path& in) { if (p.empty()) p = c.data / in; };
            fill(c.config, kGame.settings);
            fill(c.log, std::filesystem::path("logs") / (std::string(kGame.log) + ".log"));
            fill(c.saves, "saves");
            fill(c.shader_cache, std::filesystem::path("cache") / "shaders");
            fill(c.screenshots, "screenshots");
            fill(c.textures, "textures");
        }
        std::error_code ec;
        for (auto* p : {&c.game, &c.config, &c.textures, &c.log, &c.saves, &c.shader_cache, &c.screenshots, &c.data})
            if (!p->empty()) *p = std::filesystem::absolute(*p, ec);
        return c;
    }();
    return c;
}

int Instance() { return Args().instance; }
void OpenFolder(const std::filesystem::path& folder) {
    std::string url = "file://";
    for (unsigned char c : folder.string()) {
        char hex[4];
        if (std::isalnum(c) || std::strchr("/-_.~", c)) url += char(c);
        else url += (std::snprintf(hex, sizeof hex, "%%%02X", c), hex);
    }
    LOGR("opening the folder %s", folder.string().c_str());
    std::thread([url] {
        if (!SDL_OpenURL(url.c_str())) LOGW("the folder could not be opened: %s", SDL_GetError());
    }).detach();
}
std::filesystem::path TextureDir() { return Args().textures.empty() ? ExeDir() / "textures" : Args().textures; }
std::filesystem::path LogFolder() { return Args().log.empty() ? ExeDir() / "logs" : Args().log.parent_path(); }
std::filesystem::path ScreenshotDir() { return Args().screenshots.empty() ? ExeDir() / "Screenshots" : Args().screenshots; }
std::filesystem::path ShaderCacheDir() { return Args().shader_cache.empty() ? ExeDir() / "shadercache" : Args().shader_cache; }

std::filesystem::path SavesDir() {
    if (auto p = netplay::SessionSaves(); !p.empty()) return p;
    std::error_code ec;
    std::filesystem::path own = std::filesystem::is_directory(ExeDir() / "saves", ec) ? ExeDir() / "saves" : ExeDir() / "hdd";
    std::filesystem::path base = !Args().saves.empty() ? Args().saves : own;
    if (Instance() > 1) base += std::to_string(Instance());
    return base;
}

static std::atomic<int> g_exiting_with{-1};
std::atomic<int> g_quit_code{kExitOk};
int ExitingWith() { return g_exiting_with.load(); }

void Fail(int code, const std::wstring& message) {
    LOGE("Exit (%d): %s", code, Narrow(message.c_str()).c_str());
    logx::Flush();
    if (!Args().no_dialogs) {
        if (g_window) SDL_HideWindow(g_window);
        MessageBoxW(nullptr, message.c_str(), kGame.short_title, MB_ICONERROR);
    } else {
        std::fprintf(stderr, "%s\n", Narrow(message.c_str()).c_str());
    }
    netplay::End();
    g_exiting_with = code;
    std::_Exit(code);
}

void* Window() { return g_window; }

std::recursive_mutex& UiLock() {
    static std::recursive_mutex m;
    return m;
}

// no splash, and no window handed over from a previous instance: the window is up from the start
bool OpenSplash() { return false; }
void SplashFirstFrame() {}
void CloseSplash() {}
void OpenGameWindow(bool) {}
bool StartHandover() { return false; }
bool HandingOver() { return false; }
void FinishHandover() {}

// online co-op's connecting window: its lines go to the log
void NetplayStatus(const std::string& text) { LOGR("online co-op: %s", text.c_str()); }
bool NetplayCancelled() { return g_quit.load(); }
bool NetplayWindowless() { return true; }

bool FastForward() { return kernel::Speed() > 1; }

namespace {
std::atomic<bool> g_ff_on{false};
std::atomic<uint32_t> g_game_speed{1};
std::atomic<bool> g_game_speed_sound{false};
std::atomic<bool> g_speed_mutes{false};
}  // namespace

void SetGameSpeedSound(bool keep) { g_game_speed_sound = keep; }
bool SpeedMutes() { return g_speed_mutes.load(); }
void ToggleFastForward() {
    bool on = !g_ff_on.load();
    g_ff_on = on;
    LOGR("fast forward: %s", on ? "on" : "off");
}
void SetGameSpeed(uint32_t times) { g_game_speed = std::max(1u, std::min(8u, times)); }

// as main.cpp's: fast forward (F9), then the rest of the frame slept out for the frame limit
void Pace() {
    using clock = std::chrono::steady_clock;
    static clock::time_point next = clock::now();
    bool f9 = Focused() && (GetAsyncKeyState(VK_F9) & 0x8000);
    static bool f9_was = false;
    static bool toggle_was = Get().fast_forward_toggle;
    if (toggle_was && !Get().fast_forward_toggle && g_ff_on.load()) ToggleFastForward();
    toggle_was = Get().fast_forward_toggle;
    if (Get().fast_forward_toggle && f9 && !f9_was && !Paused()) ToggleFastForward();
    f9_was = f9;
    bool ff = g_ff_on.load() || (!Get().fast_forward_toggle && f9);
    uint32_t times = 1;
    if (!Paused()) {
        if (ff && !netplay::Active()) times = std::max(2u, std::min(8u, Get().fast_forward_speed));
        times = std::max(times, g_game_speed.load());
    }
    kernel::SetSpeed(times);
    g_speed_mutes = times > 1 && (!g_game_speed_sound.load() || (ff && !netplay::Active()));
    uint32_t cap = Get().fps_cap * times;
    auto now = clock::now();
    if (!cap) {
        next = now;
        return;
    }
    auto period = std::chrono::nanoseconds(1000000000ull / cap);
    next += period;
    if (next < now - period) next = now;
    // the kernel's timers wake within a few tens of microseconds: the last quarter millisecond is spun
    if (next - clock::now() > std::chrono::microseconds(300)) std::this_thread::sleep_until(next - std::chrono::microseconds(250));
    while (clock::now() < next) std::this_thread::yield();
}

uint64_t OneCoreMask() { return 1; }

void LogSystem() {
    utsname u{};
    uname(&u);
    std::string distro, cpu;
    {
        std::ifstream f("/etc/os-release");
        for (std::string line; std::getline(f, line);)
            if (line.rfind("PRETTY_NAME=", 0) == 0) {
                distro = line.substr(12);
                distro.erase(std::remove(distro.begin(), distro.end(), '"'), distro.end());
            }
    }
    {
        std::ifstream f("/proc/cpuinfo");
        for (std::string line; std::getline(f, line);)
            if (line.rfind("model name", 0) == 0) {
                size_t c = line.find(':');
                if (c != std::string::npos) cpu = line.substr(c + 2);
                break;
            }
    }
    if (kGame.version) LOGR("%s", kGame.version);
    LOGR("System: %s, Linux %s (%s)", distro.empty() ? "Linux" : distro.c_str(), u.release, u.machine);
    LOGR("CPU: %s, %u threads", cpu.empty() ? "unknown" : cpu.c_str(), std::thread::hardware_concurrency());
    const char* session = std::getenv("XDG_SESSION_TYPE");
    LOGR("Display: %s%s", SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "not started yet",
         session ? (std::string(", session ") + session).c_str() : "");
    LogSettings();
}

}  // namespace app

// Discord's status is Windows only for now
namespace discord {
void Start() {}
}  // namespace discord

int main(int argc, char** argv) {
    g_argc = argc;
    g_argv = argv;
    if (app::Args().version) {
        std::printf("%s\n", app::kGame.version ? app::kGame.version : "");
        return app::kExitOk;
    }
    if (app::Args().describe) {
        std::fputs(cfg::Describe(app::SettingsList(), app::kGame.presets).c_str(), stdout);
        return app::kExitOk;
    }
    {
        struct sigaction sa{};
        sa.sa_sigaction = CrashHandler;
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
        for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) sigaction(sig, &sa, nullptr);
    }
    bool relaunched = false;
    for (int i = 1; i < argc; i++) relaunched = relaunched || !std::strcmp(argv[i], "--relaunched");
    std::string log = app::kGame.log;
    if (app::Instance() > 1) log += "-" + std::to_string(app::Instance());
    if (!app::Args().log.empty()) log = app::Args().log.stem().string();
    logx::Init(app::LogFolder().string(), log, relaunched);
    netplay::g_status = app::NetplayStatus;
    netplay::g_cancelled = app::NetplayCancelled;
    netplay::g_windowless = app::NetplayWindowless;
    app::Load();
    if (app::kGame.init) app::kGame.init();

    SDL_SetAppMetadata(Narrow(app::kGame.title).c_str(), nullptr, nullptr);
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "0");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::string why = SDL_GetError();
        app::Fail(app::kExitNoD3D12, L"The display could not be opened: " + std::wstring(why.begin(), why.end()));
    }
    ReadDesktop();
    if (relaunched && !logx::kVerbose) LOGR("Relaunched: %s", IMAGE_XBE);
    else app::LogSystem();

    app::GameFiles game;
    if (!app::FindGame(game)) return app::kExitNoGame;

    std::string title = Narrow(app::kGame.title);
    if (app::Instance()) title += " [" + std::to_string(app::Instance()) + "]";
    g_window = SDL_CreateWindow(title.c_str(), 1280, 720, SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!g_window) {
        std::string why = SDL_GetError();
        app::Fail(app::kExitNoD3D12, L"The game window could not be made (a Vulkan graphics driver is needed): " +
                                         std::wstring(why.begin(), why.end()));
    }
    ReadDesktop();
    ApplyDisplay();
    // X11: when its connection to the display server breaks (the server went away), Xlib ends the program with
    // exit(), which takes the program's data apart under the game's threads: they crashed in whatever they touched
    // next. Ended at once instead. Wayland's SDL code reports a quit event, which the loop below takes.
    if (void* x11 = dlopen("libX11.so.6", RTLD_NOW | RTLD_NOLOAD)) {
        using Handler = int (*)(void*);
        if (auto set = reinterpret_cast<Handler (*)(Handler)>(dlsym(x11, "XSetIOErrorHandler")))
            set([](void*) -> int {
                LOGE("display: the connection to the X server was lost, closing");
                std::_Exit(1);
            });
    }
    SDL_ShowWindow(g_window);
    SDL_RaiseWindow(g_window);
    SDL_SyncWindow(g_window);
    app::SetFocus(true);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;  // the pointer is shown and hidden below, on this thread
    ImGui_ImplSDL3_InitForVulkan(g_window);
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0);
    app::OverlayInit();

    input::Init();
    ach::Start();
    discord::Start();
    if (app::kGame.window) app::kGame.window(g_window);
    if (app::Get().one_core) {
        kernel::SetGuestAffinity(app::OneCoreMask());
        LOGR("system: the game's threads on one core");
    }
    if (!kernel::Boot(std::move(game.xbe), IMAGE_XBE, game.dir.string(), app::SavesDir().string())) {
        if (kernel::g_boot_wrong_release)
            app::Fail(app::kExitWrongRelease,
                      L"This copy of the game is a different version from the US release this port was made from, so it "
                      L"can't start. Only the US version is supported for now.");
        app::Fail(1, L"The game failed to start, see the log in the logs folder.");
    }

    bool pointer_shown = true;
    while (!g_quit.load()) {
        // the pointer is hidden over the game, shown with the menu
        bool want = app::OverlayOpen();
        if (want != pointer_shown) {
            if (want) SDL_ShowCursor();
            else SDL_HideCursor();
            pointer_shown = want;
        }
        SDL_Event e;
        if (!SDL_WaitEventTimeout(&e, 50)) continue;
        do {
            {
                std::lock_guard lock(app::UiLock());
                if (ImGui::GetCurrentContext()) ImGui_ImplSDL3_ProcessEvent(&e);
            }
            switch (e.type) {
                case SDL_EVENT_QUIT:
                case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                    g_quit = true;
                    break;
                case SDL_EVENT_WINDOW_FOCUS_GAINED:
                case SDL_EVENT_WINDOW_FOCUS_LOST: {
                    bool on = e.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
                    if (!on)
                        for (auto& k : g_keys) k = false;  // no key stays held across the switch
                    app::SetFocus(on);
                    Message(WM_ACTIVATE, on ? WA_ACTIVE : WA_INACTIVE, 0);
                    break;
                }
                case SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED:
                case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
                    ReadDesktop();
                    break;
                case SDL_EVENT_GAMEPAD_ADDED:
                case SDL_EVENT_GAMEPAD_REMOVED:
                    input::DeviceEvent(e.type == SDL_EVENT_GAMEPAD_ADDED, e.gdevice.which);
                    break;
                case SDL_EVENT_KEY_DOWN:
                case SDL_EVENT_KEY_UP: {
                    uint8_t vk = VkOf(e.key.scancode);
                    if (!vk) break;
                    bool down = e.type == SDL_EVENT_KEY_DOWN;
                    g_keys[vk] = down;
                    if (!down) {
                        Message(vk == VK_F10 ? WM_SYSKEYUP : WM_KEYUP, vk, 0);
                        break;
                    }
                    bool repeat = e.key.repeat;
                    if (Message(WM_KEYDOWN, vk, repeat ? intptr_t(1) << 30 : 0) || repeat) break;
                    // the ports' own keys, as main.cpp's: \ a screenshot and the snapshot, F8 and F7 texture packs,
                    // ] the next colour look, [ sharpening off and on
                    if (vk == VK_OEM_5) {
                        gpu::g_screenshot = true;
                        app::Snapshot();
                    }
                    if (vk == 'M' && !diag::CaptureDir().empty()) app::Snapshot();
                    if (vk == VK_F8) {
                        bool off = !gpu::g_pack_off;
                        gpu::g_pack_off = off;
                        LOGR("texture packs %s (F8)", off ? "off" : "on");
                    }
                    if (vk == VK_F7) gpu::g_pack_pair = true;
                    if (vk == VK_OEM_6) {
                        static const char* const kNames[] = {"original", "film", "vivid", "dark fantasy"};
                        uint32_t n = (gpu::g_colour_look + 1) % gpu::kColourLooks;
                        gpu::g_colour_look = n;
                        LOGR("colour look %s (])", kNames[n]);
                    }
                    if (vk == VK_OEM_4 && app::Get().sharpening) {
                        bool off = !gpu::g_sharpen_off;
                        gpu::g_sharpen_off = off;
                        LOGR("sharpening %s ([)", off ? "off" : "on");
                    }
                    break;
                }
                case SDL_EVENT_MOUSE_MOTION: {
                    float density = SDL_GetWindowPixelDensity(g_window);
                    if (density <= 0) density = 1.0f;
                    g_mouse_x = int(e.motion.x * density);
                    g_mouse_y = int(e.motion.y * density);
                    // the movement itself, for mouse aiming and the mouse camera (app/keyboard.cpp)
                    Message(WM_INPUT, uintptr_t(intptr_t(e.motion.xrel)), intptr_t(e.motion.yrel));
                    break;
                }
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                case SDL_EVENT_MOUSE_BUTTON_UP: {
                    bool down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                    int vk = 0;
                    uint32_t msg = 0;
                    uintptr_t wp = 0;
                    switch (e.button.button) {
                        case SDL_BUTTON_LEFT: vk = VK_LBUTTON, msg = down ? WM_LBUTTONDOWN : WM_LBUTTONUP; break;
                        case SDL_BUTTON_RIGHT: vk = VK_RBUTTON, msg = down ? WM_RBUTTONDOWN : WM_RBUTTONUP; break;
                        case SDL_BUTTON_MIDDLE: vk = VK_MBUTTON, msg = down ? WM_MBUTTONDOWN : WM_MBUTTONUP; break;
                        case SDL_BUTTON_X1: vk = VK_XBUTTON1, msg = down ? WM_XBUTTONDOWN : 0, wp = uintptr_t(XBUTTON1) << 16; break;
                        case SDL_BUTTON_X2: vk = VK_XBUTTON2, msg = down ? WM_XBUTTONDOWN : 0, wp = uintptr_t(XBUTTON2) << 16; break;
                    }
                    if (vk) g_keys[vk] = down;
                    if (msg) Message(msg, wp, 0);
                    break;
                }
                case SDL_EVENT_MOUSE_WHEEL:
                    Message(WM_MOUSEWHEEL, uintptr_t(uint16_t(int16_t(e.wheel.y * WHEEL_DELTA))) << 16, 0);
                    break;
            }
        } while (!g_quit.load() && SDL_PollEvent(&e));
    }
    ach::Flush();
    logx::Flush();
    kernel::Shutdown(app::g_quit_code.load());
}
