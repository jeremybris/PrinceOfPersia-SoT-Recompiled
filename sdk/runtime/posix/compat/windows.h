#pragma once
// Linux: the Win32 names the shared runtime and game files use, on the C library and the SDL window
// (posix/host_sdl.cpp). Only what those files touch: this is not a Windows layer.
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>

typedef long HRESULT;
typedef void* HANDLE;
typedef void* HMODULE;
typedef void* HINSTANCE;
typedef void* HWND;
typedef void* HCURSOR;
typedef void* HMONITOR;
typedef const wchar_t* PCWSTR;
typedef unsigned int UINT;
typedef int BOOL;
typedef uint8_t BYTE;
typedef uint16_t WORD;
typedef uint32_t DWORD;
typedef uint64_t DWORD64;
typedef int32_t LONG;
typedef uintptr_t WPARAM;
typedef intptr_t LPARAM;
typedef intptr_t LRESULT;
#define WINAPI
#define CALLBACK
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#define SUCCEEDED(hr) (((HRESULT)(hr)) >= 0)
#define FAILED(hr) (((HRESULT)(hr)) < 0)
#define MAX_PATH 4096

struct RECT {
    LONG left, top, right, bottom;
};
struct POINT {
    LONG x, y;
};

// window messages and keys: the SDL window sends these to the shared handlers (app::OverlayMessage, GameInfo::message)
enum : uint32_t {
    WM_CREATE = 0x0001, WM_ACTIVATE = 0x0006, WM_CLOSE = 0x0010, WM_SETCURSOR = 0x0020, WM_INPUT = 0x00FF,
    WM_KEYDOWN = 0x0100, WM_KEYUP = 0x0101, WM_SYSKEYDOWN = 0x0104, WM_SYSKEYUP = 0x0105, WM_SYSCOMMAND = 0x0112,
    WM_LBUTTONDOWN = 0x0201, WM_LBUTTONUP = 0x0202, WM_RBUTTONDOWN = 0x0204, WM_RBUTTONUP = 0x0205,
    WM_MBUTTONDOWN = 0x0207, WM_MBUTTONUP = 0x0208, WM_MOUSEWHEEL = 0x020A, WM_XBUTTONDOWN = 0x020B,
};
enum { WA_INACTIVE = 0, WA_ACTIVE = 1, HTCLIENT = 1, SC_KEYMENU = 0xF100, XBUTTON1 = 1, XBUTTON2 = 2, WHEEL_DELTA = 120 };
enum {
    VK_LBUTTON = 0x01, VK_RBUTTON = 0x02, VK_MBUTTON = 0x04, VK_XBUTTON1 = 0x05, VK_XBUTTON2 = 0x06,
    VK_BACK = 0x08, VK_TAB = 0x09, VK_RETURN = 0x0D, VK_SHIFT = 0x10, VK_CONTROL = 0x11, VK_MENU = 0x12,
    VK_ESCAPE = 0x1B, VK_SPACE = 0x20, VK_F1 = 0x70, VK_F3 = 0x72, VK_F7 = 0x76, VK_F8 = 0x77, VK_F9 = 0x78,
    VK_F10 = 0x79, VK_LSHIFT = 0xA0, VK_RSHIFT = 0xA1, VK_LCONTROL = 0xA2, VK_RCONTROL = 0xA3, VK_LMENU = 0xA4,
    VK_RMENU = 0xA5, VK_OEM_3 = 0xC0, VK_OEM_4 = 0xDB, VK_OEM_5 = 0xDC, VK_OEM_6 = 0xDD,
};
#define LOWORD(v) ((uint16_t)((uintptr_t)(v) & 0xFFFF))
#define HIWORD(v) ((uint16_t)(((uintptr_t)(v) >> 16) & 0xFFFF))
#define GET_WHEEL_DELTA_WPARAM(wp) ((short)HIWORD(wp))
#define MAKEINTRESOURCEW(i) ((const wchar_t*)(uintptr_t)(uint16_t)(i))

// the SDL window's state (posix/host_sdl.cpp)
short GetAsyncKeyState(int vk);
HWND GetForegroundWindow();
BOOL GetCursorPos(POINT* p);          // in the window's own pixels already
BOOL GetClientRect(HWND w, RECT* r);  // the window's picture, in pixels
BOOL IsWindow(HWND w);
BOOL PostMessageW(HWND w, UINT msg, WPARAM wp, LPARAM lp);  // WM_CLOSE alone
inline BOOL ScreenToClient(HWND, POINT*) { return TRUE; }
inline HCURSOR LoadCursorW(void*, const wchar_t*) { return nullptr; }
inline HCURSOR SetCursor(HCURSOR) { return nullptr; }

enum {
    MB_OK = 0, MB_YESNO = 4, MB_ICONERROR = 0x10, MB_ICONWARNING = 0x30, MB_ICONINFORMATION = 0x40, MB_DEFBUTTON2 = 0x100,
    MB_TOPMOST = 0, MB_SETFOREGROUND = 0
};
enum { IDOK = 1, IDYES = 6, IDNO = 7 };
int MessageBoxW(HWND owner, const wchar_t* text, const wchar_t* title, UINT flags);

inline HMODULE GetModuleHandleW(const wchar_t*) { return nullptr; }
inline HMODULE GetModuleHandleA(const char*) { return nullptr; }
inline void* GetProcAddress(HMODULE, const char*) { return nullptr; }
inline HANDLE GetCurrentThread() { return nullptr; }
inline HANDLE GetCurrentProcess() { return nullptr; }
inline DWORD GetCurrentProcessId() { return DWORD(getpid()); }
inline DWORD GetCurrentThreadId() { return DWORD(gettid()); }
enum { THREAD_PRIORITY_BELOW_NORMAL = -1, THREAD_PRIORITY_NORMAL = 0, THREAD_PRIORITY_ABOVE_NORMAL = 1 };
inline BOOL SetThreadPriority(HANDLE, int) { return TRUE; }
[[noreturn]] inline BOOL TerminateProcess(HANDLE, UINT code) { std::_Exit(int(code)); }
[[noreturn]] inline void ExitProcess(UINT code) { std::_Exit(int(code)); }

inline uint64_t GetTickCount64() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return uint64_t(t.tv_sec) * 1000 + uint64_t(t.tv_nsec) / 1000000;
}
inline void Sleep(DWORD ms) { usleep(useconds_t(ms) * 1000); }

// the fine clock, in nanoseconds
struct LARGE_INTEGER {
    int64_t QuadPart;
};
inline BOOL QueryPerformanceCounter(LARGE_INTEGER* v) {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    v->QuadPart = int64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
    return TRUE;
}
inline BOOL QueryPerformanceFrequency(LARGE_INTEGER* v) {
    v->QuadPart = 1000000000;
    return TRUE;
}
struct SYSTEMTIME {
    WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
};
inline void GetLocalTime(SYSTEMTIME* st) {
    timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    struct tm tm {};
    localtime_r(&t.tv_sec, &tm);
    *st = {WORD(tm.tm_year + 1900), WORD(tm.tm_mon + 1), WORD(tm.tm_wday), WORD(tm.tm_mday), WORD(tm.tm_hour), WORD(tm.tm_min),
           WORD(tm.tm_sec), WORD(t.tv_nsec / 1000000)};
}

// a file moved over another, and the last error's number
enum { MOVEFILE_REPLACE_EXISTING = 1, MOVEFILE_COPY_ALLOWED = 2 };
inline BOOL MoveFileExW(const char* from, const char* to, DWORD) { return std::rename(from, to) == 0; }
#include <cerrno>
inline DWORD GetLastError() { return DWORD(errno); }

// the C runtime's Microsoft names
inline int _stricmp(const char* a, const char* b) { return strcasecmp(a, b); }
inline int _strnicmp(const char* a, const char* b, size_t n) { return strncasecmp(a, b, n); }
inline int _wtoi(const wchar_t* s) { return int(std::wcstol(s, nullptr, 10)); }
inline int _putenv_s(const char* name, const char* value) { return setenv(name, value, 1); }
inline int localtime_s(struct tm* out, const time_t* t) { return localtime_r(t, out) ? 0 : 1; }
// std::filesystem::path::c_str() is narrow here: a file opened by its path, the mode still written wide
inline FILE* _wfopen(const char* path, const wchar_t* mode) {
    char m[8] = {};
    for (int i = 0; i < 7 && mode[i]; i++) m[i] = char(mode[i]);
    return std::fopen(path, m);
}

// UTF-8 and wide text (wchar_t is UTF-32 here)
enum { CP_UTF8 = 65001, CP_ACP = 0 };
int WideCharToMultiByte(UINT cp, DWORD flags, const wchar_t* in, int in_len, char* out, int out_len, const char*, BOOL*);
int MultiByteToWideChar(UINT cp, DWORD flags, const char* in, int in_len, wchar_t* out, int out_len);
