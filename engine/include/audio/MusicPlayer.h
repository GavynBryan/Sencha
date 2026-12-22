#pragma once

#include <assets/data/DataAssetHandle.h>
#include <audio/AudioVoice.h>
#include <audio/MusicTrack.h>
#include <core/logging/RepeatedFailureLog.h>

#include <cstddef>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

class AsyncTaskQueue;
class AudioService;
class CompressedClipCache;
class DataAssetCache;
class Logger;
class LoggingProvider;
class TrackStream;

struct MusicRequest
{
    DataAssetHandle Track{};
    int Priority = 0;
};

// Plays the most important track that is wanted, and fades from one to the next. Main thread
// only. Docs: docs/audio/music.md.
class MusicPlayer
{
public:
    // The one that is wanted and one on its way out. A third cuts the quietest short.
    static constexpr std::size_t kMostTracks = 2;

    // Everything given outlives it.
    MusicPlayer(LoggingProvider& logging, AudioService& service, AsyncTaskQueue& tasks,
                const CompressedClipCache& clips, const DataAssetCache& tracks);
    ~MusicPlayer(); // stops what it plays

    MusicPlayer(const MusicPlayer&) = delete;
    MusicPlayer& operator=(const MusicPlayer&) = delete;

    // Invalid when it is not a loaded track.
    [[nodiscard]] DataAssetHandle Find(std::string_view path) const;

    // Once a frame, before AudioService::Tick, with every track wanted now. Of those that matter
    // as much, the one playing goes on. One that has come to its end gives way to the next.
    void Update(std::span<const MusicRequest> wanted, double wallSeconds);

    // How much of its own volume a track plays at, 0 when it does not.
    [[nodiscard]] float VolumeOf(DataAssetHandle track) const;

private:
    struct PlayingTrack
    {
        DataAssetHandle Track{};
        MusicTrack Settings{}; // kept, so one unloaded while it plays still fades out
        std::unique_ptr<TrackStream> Stream;
        VoiceId Voice{}; // none until enough is decoded
        float Faded = 0.0f; // from 0, silent, to 1

        [[nodiscard]] float Volume() const;
    };

    [[nodiscard]] const MusicTrack* SettingsOf(DataAssetHandle track) const;
    [[nodiscard]] PlayingTrack* PlayingOf(DataAssetHandle track);
    [[nodiscard]] DataAssetHandle Choose(std::span<const MusicRequest> wanted) const;
    void ForgetEnded(std::span<const MusicRequest> wanted);
    // False when its recordings cannot be played, which the log says.
    bool StartDecoding(DataAssetHandle track);
    void StartVoice(PlayingTrack& starting);
    void MakeRoomFor(const PlayingTrack& starting);
    void Fade(double seconds);

    Logger& Log;
    AudioService& Service;
    AsyncTaskQueue& Tasks;
    const CompressedClipCache& Clips;
    const DataAssetCache& Tracks;

    DataAssetHandle Current{}; // the one wanted most
    std::vector<PlayingTrack> Playing;
    std::vector<DataAssetHandle> Over; // still wanted, and done or not playable
    RepeatedFailureLog NoVoice;
};
