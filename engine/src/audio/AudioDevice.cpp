#include "AudioDevice.h"

#include "mix/ThreadedMixer.h"

#include <core/logging/Logger.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>

namespace
{
    constexpr int kFrameBytes = 2 * static_cast<int>(sizeof(float));

    void SDLCALL FillStream(void* mixer, SDL_AudioStream* stream, int neededBytes, int)
    {
        std::array<float, 1024> stereo;
        for (int frames = (neededBytes + kFrameBytes - 1) / kFrameBytes; frames > 0;)
        {
            const int block = std::min(frames, static_cast<int>(stereo.size() / 2));
            static_cast<ThreadedMixer*>(mixer)->Render(std::span(stereo).first(static_cast<std::size_t>(block) * 2));
            if (!SDL_PutAudioStreamData(stream, stereo.data(), block * kFrameBytes))
                return;
            frames -= block;
        }
    }
}

AudioDevice::AudioDevice(Logger& log, ThreadedMixer& mixer)
{
    // SDL counts these, so this holds audio open whoever else uses it.
    StartedSdlAudio = SDL_InitSubSystem(SDL_INIT_AUDIO);
    if (!StartedSdlAudio)
    {
        log.Error("SDL audio init failed: {}", SDL_GetError());
        return;
    }
    const SDL_AudioSpec spec{ .format = SDL_AUDIO_F32, .channels = 2, .freq = AudioMixer::kSampleRate };
    Stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, FillStream, &mixer);
    if (Stream == nullptr)
    {
        log.Error("no audio device: {}", SDL_GetError());
        return;
    }
    // SDL opens it paused.
    if (!SDL_ResumeAudioStreamDevice(Stream))
    {
        log.Error("audio device would not start: {}", SDL_GetError());
        SDL_DestroyAudioStream(Stream);
        Stream = nullptr;
    }
}

AudioDevice::~AudioDevice()
{
    if (Stream != nullptr)
    {
        // Taking the callback away waits out one in progress; destroying need not.
        SDL_SetAudioStreamGetCallback(Stream, nullptr, nullptr);
        SDL_DestroyAudioStream(Stream);
    }
    if (StartedSdlAudio)
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
}
