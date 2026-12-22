#include "ThreadedMixer.h"

#include <cassert>
#include <utility>

ThreadedMixer::ThreadedMixer(std::uint32_t voiceCount)
    : Shared(voiceCount)
    , Mixer(voiceCount)
    , LastStarted(voiceCount, 0)
{
}

std::optional<std::uint32_t> ThreadedMixer::FindFreeVoice(VoiceRange among) const
{
    assert(among.First + among.Count <= Shared.size());
    for (std::uint32_t voice = among.First; voice < among.First + among.Count; ++voice)
        if (IsFree(voice))
            return voice;
    return std::nullopt;
}

void ThreadedMixer::Start(std::uint32_t voice, std::shared_ptr<const AudioClip> clip, bool looping,
                          const VoiceSettings& settings)
{
    assert(clip != nullptr && ClipReader::IsPlayable(*clip));
    assert(IsFree(voice));
    SharedVoice& shared = Shared[voice];
    shared.Clip = std::move(clip);
    shared.Looping = looping;
    Set(voice, settings);
    shared.Requested.store(Request::Play, std::memory_order_relaxed);
    // Hands everything written above to the device.
    shared.StartCount.fetch_add(1, std::memory_order_release);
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
    assert(Shared[voice].Requested.load(std::memory_order_relaxed) != Request::Stop);
    Shared[voice].Requested.store(paused ? Request::Pause : Request::Play, std::memory_order_relaxed);
}

void ThreadedMixer::Stop(std::uint32_t voice)
{
    Shared[voice].Requested.store(Request::Stop, std::memory_order_relaxed);
}

bool ThreadedMixer::HasEnded(std::uint32_t voice) const
{
    const SharedVoice& shared = Shared[voice];
    // Pairs with the release in Render: once it has ended, the clip is the owner's again.
    return shared.LastEnded.load(std::memory_order_acquire) == shared.StartCount.load(std::memory_order_relaxed);
}

bool ThreadedMixer::IsFree(std::uint32_t voice) const
{
    return Shared[voice].Requested.load(std::memory_order_relaxed) == Request::Stop && HasEnded(voice);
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
            Shared[voice].LastEnded.store(LastStarted[voice], std::memory_order_release);
}

void ThreadedMixer::FollowOwner(std::uint32_t voice)
{
    const SharedVoice& shared = Shared[voice];
    // Read before the request, which is then at least as new as this start.
    const std::uint32_t startCount = shared.StartCount.load(std::memory_order_acquire);
    const Request requested = shared.Requested.load(std::memory_order_relaxed);
    if (startCount != LastStarted[voice])
    {
        // Paused before it was heard: it waits at its first sample.
        if (requested == Request::Pause)
            return;
        LastStarted[voice] = startCount;
        // Stopped before it was heard: it has already ended.
        if (requested != Request::Stop)
            (void)Mixer.Start(voice, *shared.Clip, shared.Looping, SettingsOf(shared));
    }
    if (requested == Request::Stop)
    {
        Mixer.Stop(voice);
        return;
    }
    Mixer.Set(voice, SettingsOf(shared));
    Mixer.SetPaused(voice, requested == Request::Pause);
}
