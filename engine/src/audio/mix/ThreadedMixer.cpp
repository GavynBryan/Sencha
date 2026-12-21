#include "ThreadedMixer.h"

#include <cassert>
#include <utility>

ThreadedMixer::ThreadedMixer(std::uint32_t voiceCount)
    : Shared(voiceCount)
    , Mixer(voiceCount)
    , Playing(voiceCount, 0)
{
}

std::optional<std::uint32_t> ThreadedMixer::Start(std::shared_ptr<const AudioClip> clip, bool looping,
                                                  const VoiceSettings& settings)
{
    assert(clip != nullptr && ClipReader::IsPlayable(*clip));
    for (std::uint32_t voice = 0; voice < Shared.size(); ++voice)
    {
        if (!IsFree(voice))
            continue;
        SharedVoice& shared = Shared[voice];
        shared.Clip = std::move(clip);
        shared.Looping = looping;
        Set(voice, settings);
        shared.Doing.store(Wanted::Play, std::memory_order_relaxed);
        // Hands everything written above to the device.
        shared.Started.fetch_add(1, std::memory_order_release);
        return voice;
    }
    return std::nullopt;
}

void ThreadedMixer::Set(std::uint32_t voice, const VoiceSettings& settings)
{
    SharedVoice& shared = Shared[voice];
    shared.Gain.store(settings.Gain, std::memory_order_relaxed);
    shared.Pan.store(settings.Pan, std::memory_order_relaxed);
    shared.Pitch.store(settings.Pitch, std::memory_order_relaxed);
    shared.LowPassHz.store(settings.LowPassHz, std::memory_order_relaxed);
}

void ThreadedMixer::SetPaused(std::uint32_t voice, bool paused)
{
    assert(Shared[voice].Doing.load(std::memory_order_relaxed) != Wanted::Stop);
    Shared[voice].Doing.store(paused ? Wanted::Pause : Wanted::Play, std::memory_order_relaxed);
}

void ThreadedMixer::Stop(std::uint32_t voice)
{
    Shared[voice].Doing.store(Wanted::Stop, std::memory_order_relaxed);
}

bool ThreadedMixer::HasEnded(std::uint32_t voice) const
{
    const SharedVoice& shared = Shared[voice];
    // Takes back what the device was given.
    return shared.Ended.load(std::memory_order_acquire) == shared.Started.load(std::memory_order_relaxed);
}

bool ThreadedMixer::IsFree(std::uint32_t voice) const
{
    return Shared[voice].Doing.load(std::memory_order_relaxed) == Wanted::Stop && HasEnded(voice);
}

void ThreadedMixer::ReleaseFinishedClips()
{
    for (std::uint32_t voice = 0; voice < Shared.size(); ++voice)
        if (IsFree(voice))
            Shared[voice].Clip.reset();
}

VoiceSettings ThreadedMixer::SettingsOf(const SharedVoice& shared)
{
    return { .Gain = shared.Gain.load(std::memory_order_relaxed),
             .Pan = shared.Pan.load(std::memory_order_relaxed),
             .Pitch = shared.Pitch.load(std::memory_order_relaxed),
             .LowPassHz = shared.LowPassHz.load(std::memory_order_relaxed) };
}

void ThreadedMixer::Render(std::span<float> stereo)
{
    for (std::uint32_t voice = 0; voice < Shared.size(); ++voice)
        FollowOwner(voice);
    Mixer.Render(stereo);
    for (std::uint32_t voice = 0; voice < Shared.size(); ++voice)
        if (!Mixer.IsSounding(voice))
            Shared[voice].Ended.store(Playing[voice], std::memory_order_release);
}

void ThreadedMixer::FollowOwner(std::uint32_t voice)
{
    const SharedVoice& shared = Shared[voice];
    const std::uint32_t started = shared.Started.load(std::memory_order_acquire);
    const Wanted wanted = shared.Doing.load(std::memory_order_relaxed);
    if (started != Playing[voice])
    {
        Playing[voice] = started;
        // Stopped before it was ever heard: it has already ended.
        if (wanted != Wanted::Stop)
            (void)Mixer.Start(voice, *shared.Clip, shared.Looping, SettingsOf(shared));
    }
    if (wanted == Wanted::Stop)
        return Mixer.Stop(voice);
    Mixer.Set(voice, SettingsOf(shared));
    Mixer.SetPaused(voice, wanted == Wanted::Pause);
}
