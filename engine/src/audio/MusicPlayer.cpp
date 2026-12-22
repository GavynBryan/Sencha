#include <audio/MusicPlayer.h>

#include "TrackStream.h"

#include <assets/data/DataAssetCache.h>
#include <audio/AudioService.h>
#include <audio/CompressedClipCache.h>
#include <core/logging/LoggingProvider.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <utility>

namespace
{
constexpr std::uint8_t kMusicPriority = 255; // never what goes silent when too much plays

float ShareOfFade(double seconds, float fadeSeconds)
{
    return fadeSeconds > 0.0f ? static_cast<float>(seconds) / fadeSeconds : 1.0f;
}
} // namespace

// Two tracks that know nothing of each other add up by their energy. A straight line each would
// leave a dip in the middle of a crossfade.
float MusicPlayer::PlayingTrack::Volume() const
{
    return std::sin(Faded * std::numbers::pi_v<float> * 0.5f);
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
    for (const PlayingTrack& playing : Playing)
        Service.Stop(playing.Voice);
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

MusicPlayer::PlayingTrack* MusicPlayer::PlayingOf(DataAssetHandle track)
{
    const auto found = std::ranges::find(Playing, track, &PlayingTrack::Track);
    return found != Playing.end() ? &*found : nullptr;
}

float MusicPlayer::VolumeOf(DataAssetHandle track) const
{
    const auto found = std::ranges::find(Playing, track, &PlayingTrack::Track);
    return found != Playing.end() && found->Voice.IsValid() ? found->Volume() : 0.0f;
}

DataAssetHandle MusicPlayer::Choose(std::span<const MusicRequest> wanted) const
{
    MusicRequest best;
    for (const MusicRequest& request : wanted)
    {
        if (SettingsOf(request.Track) == nullptr || std::ranges::find(Over, request.Track) != Over.end())
            continue;
        const bool isBetter = request.Priority > best.Priority
            || (request.Priority == best.Priority && best.Track != Current
                && (request.Track == Current || request.Track.Index < best.Track.Index));
        if (!best.Track.IsValid() || isBetter)
            best = request;
    }
    return best.Track;
}

void MusicPlayer::ForgetEnded(std::span<const MusicRequest> wanted)
{
    std::erase_if(Playing, [&](const PlayingTrack& playing) {
        if (!playing.Voice.IsValid() || Service.GetState(playing.Voice) != VoiceState::Idle)
            return false;
        // A loop whose voice was taken by something else starts again.
        if (playing.Settings.Loop.empty())
            Over.push_back(playing.Track);
        return true;
    });
    std::erase_if(Over, [&](DataAssetHandle track) {
        return std::ranges::find(wanted, track, &MusicRequest::Track) == wanted.end();
    });
}

bool MusicPlayer::StartDecoding(DataAssetHandle track)
{
    const MusicTrack& settings = *SettingsOf(track);
    std::shared_ptr<const CompressedClip> opening = Clips.Share(Clips.Find(settings.Opening));
    std::shared_ptr<const CompressedClip> loop = Clips.Share(Clips.Find(settings.Loop));
    const bool allLoaded = (opening != nullptr || settings.Opening.empty()) && (loop != nullptr || settings.Loop.empty());
    if (!allLoaded || !TrackDecoder::CanJoin(opening.get(), loop.get()))
    {
        Log.Error("'{}' does not play: {}", Tracks.GetName(track),
                  allLoaded ? "a recording has more than two channels, or the two differ in sample rate or channels"
                            : "a recording is not loaded");
        return false;
    }
    Playing.push_back({ .Track = track,
                        .Settings = settings,
                        .Stream = std::make_unique<TrackStream>(TrackDecoder(std::move(opening), std::move(loop))) });
    return true;
}

void MusicPlayer::MakeRoomFor(const PlayingTrack& starting)
{
    const auto isHeard = [&](const PlayingTrack& playing) { return playing.Voice.IsValid(); };
    if (static_cast<std::size_t>(std::ranges::count_if(Playing, isHeard)) < kMostTracks)
        return;
    PlayingTrack* quietest = nullptr;
    for (PlayingTrack& playing : Playing)
        if (&playing != &starting && isHeard(playing) && (quietest == nullptr || playing.Faded < quietest->Faded))
            quietest = &playing;
    Service.Stop(quietest->Voice);
    quietest->Voice = {};
}

void MusicPlayer::StartVoice(PlayingTrack& starting)
{
    MakeRoomFor(starting);
    starting.Faded = starting.Settings.FadeInSeconds > 0.0f ? 0.0f : 1.0f;
    starting.Voice = Service.PlayStream(starting.Stream->Samples(), { .Bus = starting.Settings.Bus,
                                                                      .Gain = starting.Settings.Gain * starting.Volume(),
                                                                      .Priority = kMusicPriority });
    // With another on its way out, the bus may only have room for one, and this waits for it.
    if (!starting.Voice.IsValid() && Playing.size() == 1 && NoVoice.Record())
        Log.Warn("'{}' is waiting: bus '{}' is not there or has no room", Tracks.GetName(starting.Track),
                 starting.Settings.Bus);
}

void MusicPlayer::Fade(double seconds)
{
    const PlayingTrack* current = PlayingOf(Current);
    const bool isCurrentReady = current == nullptr || current->Stream->HasBegun();
    for (PlayingTrack& playing : Playing)
    {
        if (!playing.Voice.IsValid())
            continue;
        // Read again, so a change made while the game runs is heard at once.
        if (const MusicTrack* loaded = SettingsOf(playing.Track))
            playing.Settings = *loaded;
        if (playing.Track == Current)
            playing.Faded = std::min(1.0f, playing.Faded + ShareOfFade(seconds, playing.Settings.FadeInSeconds));
        else if (isCurrentReady)
            playing.Faded = std::max(0.0f, playing.Faded - ShareOfFade(seconds, playing.Settings.FadeOutSeconds));
        if (playing.Track != Current && playing.Faded <= 0.0f)
        {
            Service.Stop(playing.Voice);
            playing.Voice = {};
            continue;
        }
        Service.SetGainPanAndPitch(playing.Voice, playing.Settings.Gain * playing.Volume(), 0.0f, 1.0f);
    }
    std::erase_if(Playing, [&](const PlayingTrack& playing) {
        return !playing.Voice.IsValid() && playing.Track != Current;
    });
}

void MusicPlayer::Update(std::span<const MusicRequest> wanted, double wallSeconds)
{
    ForgetEnded(wanted);
    Current = Choose(wanted);
    while (Current.IsValid() && PlayingOf(Current) == nullptr && !StartDecoding(Current))
    {
        Over.push_back(Current);
        Current = Choose(wanted);
    }
    if (PlayingTrack* current = PlayingOf(Current);
        current != nullptr && !current->Voice.IsValid() && current->Stream->HasBegun())
        StartVoice(*current);
    Fade(wallSeconds);
    for (PlayingTrack& playing : Playing)
        playing.Stream->DecodeAhead(Tasks);
    if (const auto waited = NoVoice.EndPeriod())
        Log.Info("music no longer waits for its bus, after {} frames", waited->Periods);
}
