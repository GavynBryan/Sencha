#pragma once

class Logger;
class ThreadedMixer;
struct SDL_AudioStream;

// The machine's default output, asking a mixer for sound on a thread of the driver's
// own. The mixer outlives it. Nothing on that thread may wait, allocate, log or read a
// file (CLAUDE.md, "Concurrency and determinism").
class AudioDevice
{
public:
    AudioDevice(Logger& log, ThreadedMixer& mixer);
    // Returns once the device's thread will not call the mixer again.
    ~AudioDevice();

    AudioDevice(const AudioDevice&) = delete;
    AudioDevice& operator=(const AudioDevice&) = delete;

    [[nodiscard]] bool IsOpen() const { return Stream != nullptr; }

private:
    SDL_AudioStream* Stream = nullptr;
    bool StartedSdlAudio = false;
};
