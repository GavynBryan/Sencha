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

void ThreadedMixer::Start(std::uint32_t voice, SharedSoundClips clips, const VoiceSettings& settings)
{
    assert(clips.View().IsPlayable());
    assert(IsFree(voice));
    Shared[voice].Clips = std::move(clips);
    Shared[voice].Stream = nullptr;
    HandOver(voice, settings);
}

void ThreadedMixer::Start(std::uint32_t voice, std::shared_ptr<SampleRing> stream, const VoiceSettings& settings)
{
    assert(stream != nullptr);
    assert(IsFree(voice));
    Shared[voice].Clips = {};
    Shared[voice].Stream = std::move(stream);
    HandOver(voice, settings);
}

void ThreadedMixer::HandOver(std::uint32_t voice, const VoiceSettings& settings)
{
    SharedVoice& shared = Shared[voice];
    Set(voice, settings);
    shared.WasLetGo.store(false, std::memory_order_relaxed);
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
    shared.RoomShare.store(settings.RoomShare, std::memory_order_relaxed);
}

void ThreadedMixer::SetRoom(const RoomSound& room)
{
    Room.RingSeconds.store(room.RingSeconds, std::memory_order_relaxed);
    Room.RingHighShare.store(room.RingHighShare, std::memory_order_relaxed);
    Room.RingLevel.store(room.RingLevel, std::memory_order_relaxed);
    Room.EchoSeconds.store(room.EchoSeconds, std::memory_order_relaxed);
    Room.EchoLevel.store(room.EchoLevel, std::memory_order_relaxed);
}

void ThreadedMixer::SetRoomLevel(float gain, float lowPassHz)
{
    Room.Gain.store(gain, std::memory_order_relaxed);
    Room.LowPassHz.store(lowPassHz, std::memory_order_relaxed);
}

void ThreadedMixer::SetPaused(std::uint32_t voice, bool paused)
{
    assert(Shared[voice].Requested.load(std::memory_order_relaxed) != Request::Stop);
    Shared[voice].Requested.store(paused ? Request::Pause : Request::Play, std::memory_order_relaxed);
}

void ThreadedMixer::LetGo(std::uint32_t voice)
{
    Shared[voice].WasLetGo.store(true, std::memory_order_relaxed);
}

void ThreadedMixer::Stop(std::uint32_t voice)
{
    Shared[voice].Requested.store(Request::Stop, std::memory_order_relaxed);
}

bool ThreadedMixer::HasEnded(std::uint32_t voice) const
{
    const SharedVoice& shared = Shared[voice];
    // Pairs with the release in Render: once it has ended, the clips are the owner's again.
    return shared.LastEnded.load(std::memory_order_acquire) == shared.StartCount.load(std::memory_order_relaxed);
}

bool ThreadedMixer::IsFree(std::uint32_t voice) const
{
    return Shared[voice].Requested.load(std::memory_order_relaxed) == Request::Stop && HasEnded(voice);
}

void ThreadedMixer::ReleaseFinished()
{
    for (std::uint32_t voice = 0; voice < Shared.size(); ++voice)
    {
        if (!IsFree(voice))
            continue;
        Shared[voice].Clips = {};
        Shared[voice].Stream = nullptr;
    }
}

VoiceSettings ThreadedMixer::SettingsOf(const SharedVoice& shared)
{
    return { .Gain = shared.Gain.load(std::memory_order_relaxed),
             .Pan = shared.Pan.load(std::memory_order_relaxed),
             .Pitch = shared.Pitch.load(std::memory_order_relaxed),
             .LowPassHz = shared.LowPassHz.load(std::memory_order_relaxed),
             .RoomShare = shared.RoomShare.load(std::memory_order_relaxed) };
}

void ThreadedMixer::Render(std::span<float> stereo)
{
    for (std::uint32_t voice = 0; voice < Shared.size(); ++voice)
        FollowOwner(voice);
    FollowRoom();
    Mixer.Render(stereo);
    for (std::uint32_t voice = 0; voice < Shared.size(); ++voice)
        if (!Mixer.IsSounding(voice))
            Shared[voice].LastEnded.store(LastStarted[voice], std::memory_order_release);
}

void ThreadedMixer::FollowRoom()
{
    Mixer.SetRoom({ .RingSeconds = Room.RingSeconds.load(std::memory_order_relaxed),
                    .RingHighShare = Room.RingHighShare.load(std::memory_order_relaxed),
                    .RingLevel = Room.RingLevel.load(std::memory_order_relaxed),
                    .EchoSeconds = Room.EchoSeconds.load(std::memory_order_relaxed),
                    .EchoLevel = Room.EchoLevel.load(std::memory_order_relaxed) });
    Mixer.SetRoomLevel(Room.Gain.load(std::memory_order_relaxed), Room.LowPassHz.load(std::memory_order_relaxed));
}

void ThreadedMixer::Begin(std::uint32_t voice)
{
    const SharedVoice& shared = Shared[voice];
    if (shared.Stream != nullptr)
        (void)Mixer.Start(voice, *shared.Stream, SettingsOf(shared));
    else
        (void)Mixer.Start(voice, shared.Clips.View(), SettingsOf(shared));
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
            Begin(voice);
    }
    if (requested == Request::Stop)
    {
        Mixer.Stop(voice);
        return;
    }
    Mixer.Set(voice, SettingsOf(shared));
    Mixer.SetPaused(voice, requested == Request::Pause);
    if (shared.WasLetGo.load(std::memory_order_relaxed))
        Mixer.LetGo(voice);
}
