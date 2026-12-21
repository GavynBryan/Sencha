#pragma once

#include "AudioMixer.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

// An AudioMixer two threads share without waiting for each other. The owner says what
// each voice should be doing; the device's thread reads that whenever it needs sound
// and says which voices have ended. There is no queue to fill, so no Stop is lost.
// Docs: docs/audio/mixer.md, "Two threads".
class ThreadedMixer
{
public:
    explicit ThreadedMixer(std::uint32_t voiceCount);

    // The owner's side.

    // A voice playing the clip, which it keeps alive; nullopt when all are taken. The
    // caller gives every voice back with Stop, whether or not it has ended.
    [[nodiscard]] std::optional<std::uint32_t> Start(std::shared_ptr<const AudioClip> clip, bool looping,
                                                     const VoiceSettings& settings);
    void Set(std::uint32_t voice, const VoiceSettings& settings);
    void SetPaused(std::uint32_t voice, bool paused);
    void Stop(std::uint32_t voice);
    [[nodiscard]] bool HasEnded(std::uint32_t voice) const;
    // Drops the clips of voices that were given back and have finished fading.
    void ReleaseFinishedClips();

    // The device's side.

    void Render(std::span<float> stereo);

private:
    enum class Wanted : std::uint8_t
    {
        Play,
        Pause,
        Stop,
    };

    // Clip and Looping are plain because only one side has them at a time: the owner
    // until it advances Started, the device until it sets Ended to match.
    struct SharedVoice
    {
        std::shared_ptr<const AudioClip> Clip;
        bool Looping = false;
        std::atomic<std::uint32_t> Started{ 0 };
        std::atomic<std::uint32_t> Ended{ 0 };

        std::atomic<Wanted> Doing{ Wanted::Stop };
        std::atomic<float> Gain{ 0.0f };
        std::atomic<float> Pan{ 0.0f };
        std::atomic<float> Pitch{ 1.0f };
        std::atomic<float> LowPassHz{ kUnfilteredHz };
    };

    [[nodiscard]] bool IsFree(std::uint32_t voice) const;
    [[nodiscard]] static VoiceSettings SettingsOf(const SharedVoice& shared);
    void FollowOwner(std::uint32_t voice);

    std::vector<SharedVoice> Shared;

    // The device's alone.
    AudioMixer Mixer;
    std::vector<std::uint32_t> Playing;
};
