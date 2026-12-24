// A film run to its end at once: set by the game's hooks while a film the player chose to skip plays, read by
// BinkNextFrame (bink.cpp), which then steps to the film's last frame.
#pragma once
#include <atomic>

namespace bink {
inline std::atomic<bool> g_end_film{false};
}
