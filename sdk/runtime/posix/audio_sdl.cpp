// Linux: the mixer's output through SDL3's audio (PipeWire, PulseAudio or ALSA, whichever the system has). The
// Windows one is audio/xaudio2.cpp.
#include <algorithm>
#include <chrono>
#include <thread>
#include <vector>

#include <SDL3/SDL.h>

#include "app/app.h"
#include "audio/audio.h"
#include "core/log.h"

namespace audio {

namespace {

std::function<void(float*, uint32_t)> g_render;
uint32_t g_channels = 2;

// SDL asks for more sound as the device plays it: mixed 10 ms at a time, as the mixer is on Windows
void Feed(void*, SDL_AudioStream* stream, int additional, int) {
    constexpr uint32_t kFrames = kRate / 100;
    static std::vector<float> buf;
    buf.resize(size_t(kFrames) * g_channels);
    const int bytes = int(buf.size() * sizeof(float));
    for (; additional > 0; additional -= bytes) {
        // paused (app::Held): the mixer takes no time, so the game's sounds wait where they were; muted, they play on unheard
        if (app::Held()) std::fill(buf.begin(), buf.end(), 0.0f);
        else {
            g_render(buf.data(), kFrames);
            if (app::Muted()) std::fill(buf.begin(), buf.end(), 0.0f);
        }
        SDL_PutAudioStreamData(stream, buf.data(), bytes);
    }
}

// no sound device: the mixer still runs at its own pace, unheard, so the game's music and timing carry on
void RunSilent() {
    std::thread([] {
        std::vector<float> buf(size_t(kRate / 100) * g_channels);
        auto next = std::chrono::steady_clock::now();
        for (;;) {
            if (!app::Held()) g_render(buf.data(), kRate / 100);
            next += std::chrono::milliseconds(10);
            std::this_thread::sleep_until(next);
        }
    }).detach();
}

}  // namespace

uint32_t Channels() {
    static const uint32_t n = [] {
        uint32_t want = app::Get().speakers;  // 0 auto, 1 stereo, 2 5.1
        if (want == 1) {
            LOGR("audio: stereo (the Speakers setting)");
            return 2u;
        }
        if (want == 2) {
            LOGR("audio: 5.1 surround (the Speakers setting)");
            return 6u;
        }
        // auto: 5.1 when the system's sound device is set up with six channels or more
        SDL_AudioSpec spec{};
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) && SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr) &&
            spec.channels >= 6) {
            LOGR("audio: 5.1 surround (the sound device has %d channels)", spec.channels);
            return 6u;
        }
        LOGR("audio: stereo");
        return 2u;
    }();
    return n;
}

void StartOutput(std::function<void(float*, uint32_t)> render) {
    g_channels = Channels();
    g_render = std::move(render);
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        LOGE("audio: SDL's sound did not start (%s), no sound", SDL_GetError());
        RunSilent();
        return;
    }
    // 20 ms asked of the device at a time: low delay without running dry
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "960");
    SDL_AudioSpec spec{SDL_AUDIO_F32, int(g_channels), int(kRate)};
    SDL_AudioStream* stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, Feed, nullptr);
    if (!stream) {
        LOGE("audio: no sound device could be opened (%s), no sound", SDL_GetError());
        RunSilent();
        return;
    }
    SDL_ResumeAudioStreamDevice(stream);
    LOGR("audio: output %u channels through SDL (%s)", g_channels, SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "?");
}

}  // namespace audio
