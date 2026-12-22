#include <audio/MusicPlayer.h>

#include "ShareOfFade.h"
#include "TrackStream.h"

#include <assets/data/DataAssetCache.h>
#include <audio/AudioService.h>
#include <audio/CompressedClipCache.h>
#include <core/logging/LoggingProvider.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <tuple>
#include <utility>

namespace
{
constexpr std::uint8_t kMusicVoicePriority = 255; // never what goes silent when too much plays
} // namespace

// Two unrelated sounds add up by their energy, so a crossfade of straight lines would dip in the middle.
float MusicPlayer::ActiveTrack::FadeGain() const
{
    return std::sin(FadeLevel * std::numbers::pi_v<float> * 0.5f);
}

MusicPlayer::MusicPlayer(LoggingProvider& logging, AudioService& service, AsyncTaskQueue& tasks,
                         const CompressedClipCache& clips, const DataAssetCache& tracks)
    : Log(logging.GetLogger<MusicPlayer>())
    , Service(service)
    , Tasks(tasks)
    , Clips(clips)
    , Tracks(tracks)
{
}

MusicPlayer::~MusicPlayer()
{
    for (const ActiveTrack& active : Active)
        Service.Stop(active.Voice);
}

const MusicTrack* MusicPlayer::SettingsOf(DataAssetHandle track) const
{
    return Tracks.TryGet<MusicTrack>(track, kMusicTrackType);
}

DataAssetHandle MusicPlayer::Find(std::string_view path) const
{
    const DataAssetHandle track = Tracks.Find(path);
    return SettingsOf(track) != nullptr ? track : DataAssetHandle{};
}

MusicPlayer::ActiveTrack* MusicPlayer::ActiveOf(DataAssetHandle track)
{
    const auto found = std::ranges::find(Active, track, &ActiveTrack::Track);
    return found != Active.end() ? &*found : nullptr;
}

float MusicPlayer::VolumeOf(DataAssetHandle track) const
{
    const auto found = std::ranges::find(Active, track, &ActiveTrack::Track);
    return found != Active.end() && found->Voice.IsValid() ? found->FadeGain() : 0.0f;
}

DataAssetHandle MusicPlayer::Choose(std::span<const MusicRequest> wanted) const
{
    // The index only makes the choice the same whatever order the requests come in.
    const auto worth = [&](const MusicRequest& request) {
        return std::tuple(request.Priority, request.Track == Chosen, ~request.Track.Index);
    };
    const MusicRequest* best = nullptr;
    for (const MusicRequest& request : wanted)
    {
        const bool canPlay = SettingsOf(request.Track) != nullptr
            && std::ranges::find(Skipped, request.Track) == Skipped.end();
        if (canPlay && (best == nullptr || worth(request) > worth(*best)))
            best = &request;
    }
    return best != nullptr ? best->Track : DataAssetHandle{};
}

void MusicPlayer::ForgetEnded()
{
    std::erase_if(Active, [&](const ActiveTrack& active) {
        if (active.Stream->IsAtEnd() && !active.Stream->HasSamples())
        {
            Log.Error("'{}' does not play: nothing in its recordings can be decoded", Tracks.GetName(active.Track));
            Skipped.push_back(active.Track);
            return true;
        }
        if (!active.Voice.IsValid() || Service.GetState(active.Voice) != VoiceState::Idle)
            return false;
        // One not at its end lost its voice to something else on its bus, and may start over.
        if (active.Stream->IsAtEnd())
            Skipped.push_back(active.Track);
        return true;
    });
}

bool MusicPlayer::CreateStream(DataAssetHandle track)
{
    const MusicTrack& settings = *SettingsOf(track);
    const auto refuse = [&](std::string_view reason) {
        Log.Error("'{}' does not play: {}", Tracks.GetName(track), reason);
        return false;
    };
    if (!Service.HasBus(settings.Bus))
        return refuse("there is no bus of the name it gives");
    std::shared_ptr<const CompressedClip> opening = Clips.Share(Clips.Find(settings.Opening));
    std::shared_ptr<const CompressedClip> loop = Clips.Share(Clips.Find(settings.Loop));
    if ((opening == nullptr && !settings.Opening.empty()) || (loop == nullptr && !settings.Loop.empty()))
        return refuse("a recording is not loaded");
    if (!TrackDecoder::CanJoin(opening.get(), loop.get()))
        return refuse("a recording has more than two channels, or the two differ in sample rate or channels");
    Active.push_back({ .Track = track,
                       .Settings = settings,
                       .Stream = std::make_unique<TrackStream>(TrackDecoder(std::move(opening), std::move(loop))) });
    return true;
}

void MusicPlayer::MakeRoomFor(const ActiveTrack& starting)
{
    const auto isHeard = [](const ActiveTrack& active) { return active.Voice.IsValid(); };
    if (static_cast<std::size_t>(std::ranges::count_if(Active, isHeard)) < kMostTracks)
        return;
    ActiveTrack* mostFaded = nullptr;
    for (ActiveTrack& active : Active)
        if (&active != &starting && isHeard(active)
            && (mostFaded == nullptr || active.FadeLevel < mostFaded->FadeLevel))
            mostFaded = &active;
    Service.Stop(mostFaded->Voice);
    mostFaded->Voice = {};
}

void MusicPlayer::StartVoice(ActiveTrack& starting)
{
    MakeRoomFor(starting);
    starting.FadeLevel = starting.Settings.FadeInSeconds > 0.0f ? 0.0f : 1.0f;
    starting.Voice = Service.PlayStream(starting.Stream->Ring(), { .Bus = starting.Settings.Bus,
                                                                   .Gain = starting.Settings.Gain * starting.FadeGain(),
                                                                   .Priority = kMusicVoicePriority });
    // With another on its way out, the bus may only have room for one, and this waits for it.
    if (!starting.Voice.IsValid() && Active.size() == 1 && NoVoice.Record())
        Log.Warn("'{}' is waiting: bus '{}' has no room", Tracks.GetName(starting.Track), starting.Settings.Bus);
}

void MusicPlayer::AdvanceFades(double seconds)
{
    // The old one stays as it is until the new one can be heard, so there is no silence between.
    const ActiveTrack* chosen = ActiveOf(Chosen);
    const bool canFadeOut = chosen == nullptr || chosen->Stream->HasSamples();
    for (ActiveTrack& active : Active)
    {
        if (!active.Voice.IsValid())
            continue;
        // Read again, so its gain and fades can be tuned by ear while it plays.
        if (const MusicTrack* loaded = SettingsOf(active.Track))
            active.Settings = *loaded;
        if (active.Track == Chosen)
            active.FadeLevel = std::min(1.0f, active.FadeLevel + ShareOfFade(seconds, active.Settings.FadeInSeconds));
        else if (canFadeOut)
            active.FadeLevel = std::max(0.0f, active.FadeLevel - ShareOfFade(seconds, active.Settings.FadeOutSeconds));
        Service.SetGainPanAndPitch(active.Voice, active.Settings.Gain * active.FadeGain(), 0.0f, 1.0f);
    }
}

void MusicPlayer::StopFadedOut()
{
    std::erase_if(Active, [&](const ActiveTrack& active) {
        if (active.Track == Chosen || (active.Voice.IsValid() && active.FadeLevel > 0.0f))
            return false;
        Service.Stop(active.Voice);
        return true;
    });
}

void MusicPlayer::Update(std::span<const MusicRequest> wanted, double wallSeconds)
{
    ForgetEnded();
    std::erase_if(Skipped, [&](DataAssetHandle track) {
        return std::ranges::find(wanted, track, &MusicRequest::Track) == wanted.end();
    });
    Chosen = Choose(wanted);
    // Comes to an end because Choose passes over what is skipped.
    while (Chosen.IsValid() && ActiveOf(Chosen) == nullptr && !CreateStream(Chosen))
    {
        Skipped.push_back(Chosen);
        Chosen = Choose(wanted);
    }
    if (ActiveTrack* chosen = ActiveOf(Chosen);
        chosen != nullptr && !chosen->Voice.IsValid() && chosen->Stream->HasSamples())
        StartVoice(*chosen);
    AdvanceFades(wallSeconds);
    StopFadedOut();
    for (ActiveTrack& active : Active)
        active.Stream->DecodeAhead(Tasks);
    if (const auto waited = NoVoice.EndPeriod())
        Log.Info("music no longer waits for its bus, after {} frames", waited->Periods);
}
