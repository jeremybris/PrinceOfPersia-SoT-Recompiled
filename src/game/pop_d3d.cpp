// Prince of Persia: The Sands of Time: host versions of XDK calls the SDK does not replace.
// Addresses are in config/manual.toml; argument counts are from each function's ret imm16.
#include <cstdint>

#include "core/log.h"
#include "kernel/memory.h"
#include "xdk/hle.h"
#include "xdk/layout.h"

using kernel::R32;
using kernel::W32;

// ---- push buffers
// The game keeps each material's states and each mesh's draws in recorded push buffers (D3DDevice_CreatePushBuffer
// 0x376D70 at 0xD6F07, record at 0xD6F12, replay at 0xD0FA4, 0xD7010, 0xD71EE) and runs them every frame. The runtime
// records and replays the calls (sdk/runtime/xdk/d3d8.cpp, "recorded push buffers").
// ---- video overlay
// (surface, src rect, dst rect, enable colour key, colour key): the movies (Bink, video\*.int) are shown through the
// NV2A's video overlay, a YUY2 surface the console scales over the frame buffer. The original writes the overlay
// registers, which do not exist here.
// The runtime's D3DDevice_UpdateOverlay (sdk/runtime/xdk/d3d8.cpp) presents the surface as the frame.

// ---- Xbox Live
// (XONLINE_USER* users, DWORD* count). The host answers XOnlineStartup itself, so the library's own state is never
// set up and the original returns XONLINE_E_NOT_INITIALIZED (0x80150005); the Xbox Live UI library (UIX, start-up
// 0x33ACA3) then fails and the game shows its damaged disc screen. A console with no accounts answers S_OK, count 0.
HLE_STDCALL(XOnlineGetUsers, 2) {
    if (a[1]) W32(a[1], 0);
    LOG_FIRST(1, "pop: XOnlineGetUsers answers no accounts");
    return 0;
}
