#pragma once

#include "AudioMixer.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

// Voices next to each other. Sounds sharing a range cannot take a voice outside it.
struct VoiceRange
{
    std::uint32_t First = 0;
    std::uint32_t Count = 0;
};

// An AudioMixer two threads share without waiting for each other. The owner says what
// each voice should be doing; the device's thread reads that whenever it needs sound
// and says which voices have ended. There is no queue to fill, so no Stop is lost.
// Docs: docs/audio/mixer.md, "Two threads".
class ThreadedMixer
{
public:
    explicit ThreadedMixer(std::uint32_t voiceCount);

    // The owner's side.

    // One found free stays free until it is started.
    [[nodiscard]] std::optional<std::uint32_t> FindFreeVoice(VoiceRange among) const;
    // Plays the clip on a free voice and keeps the clip alive. The caller gives every voice
    // back with Stop, even one that has ended.
    void Start(std::uint32_t voice, std::shared_ptr<const AudioClip> clip, bool looping,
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
    enum class Request : std::uint8_t
    {
        Play,
        Pause,
        Stop,
    };

    // Clip and Looping are plain because only one side has them at a time: the owner
    // until it advances StartCount, the device until it sets LastEnded to match.
    struct SharedVoice
    {
        std::shared_ptr<const AudioClip> Clip;
        bool Looping = false;
        std::atomic<std::uint32_t> StartCount{ 0 };
        std::atomic<std::uint32_t> LastEnded{ 0 }; // the StartCount of the last sound to end

        std::atomic<Request> Requested{ Request::Stop };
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
    std::vector<std::uint32_t> LastStarted; // the StartCount of the last sound it began, per voice
};
