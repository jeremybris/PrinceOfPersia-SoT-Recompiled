#pragma once
// Linux: what the shared runtime asks of the SDL window (posix/host_sdl.cpp)
#include <cstdint>

namespace app::posix {

// Vulkan through the SDL window: the instance extensions its surface needs, and the surface (VkInstance, VkSurfaceKHR)
const char* const* VulkanExtensions(uint32_t* count);
bool CreateSurface(void* instance, uint64_t* surface);
// the menu's frame start (ImGui's SDL backend), UiLock held
void UiNewFrame();
// the main screen's desktop mode, in pixels
void DesktopMode(uint32_t& width, uint32_t& height);

}  // namespace app::posix

namespace input {
// the window's event loop hands the controller notices on (plugged in, taken out): the main thread
void DeviceEvent(bool added, uint32_t id);
}  // namespace input
