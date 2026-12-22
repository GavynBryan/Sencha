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
    // The most heard at once: the chosen one and one on its way out. One more may be decoding.
    static constexpr std::size_t kMostTracks = 2;

    // Everything given outlives it.
    MusicPlayer(LoggingProvider& logging, AudioService& service, AsyncTaskQueue& tasks,
                const CompressedClipCache& clips, const DataAssetCache& tracks);
    ~MusicPlayer(); // stops what it plays

    MusicPlayer(const MusicPlayer&) = delete;
    MusicPlayer& operator=(const MusicPlayer&) = delete;

    // Invalid when it is not a loaded track.
    [[nodiscard]] DataAssetHandle Find(std::string_view path) const;

    // Once a frame, before AudioService::Tick, with every track wanted now. Of two with the same
    // priority the one playing goes on. One that has come to its end gives way to the next.
    void Update(std::span<const MusicRequest> wanted, double wallSeconds);

    // How far a track is faded in, as a gain, without its own gain. 0 when it is not heard.
    [[nodiscard]] float VolumeOf(DataAssetHandle track) const;

private:
    struct ActiveTrack
    {
        DataAssetHandle Track{};
        MusicTrack Settings{}; // kept, so one unloaded while it plays still fades out
        std::unique_ptr<TrackStream> Stream;
        VoiceId Voice{}; // none until enough is decoded
        float FadeLevel = 0.0f; // from 0, silent, to 1

        [[nodiscard]] float FadeGain() const;
    };

    [[nodiscard]] const MusicTrack* SettingsOf(DataAssetHandle track) const;
    [[nodiscard]] ActiveTrack* ActiveOf(DataAssetHandle track);
    [[nodiscard]] DataAssetHandle Choose(std::span<const MusicRequest> wanted) const;
    void ForgetEnded();
    // False when it cannot be played, which the log says.
    bool CreateStream(DataAssetHandle track);
    void StartVoice(ActiveTrack& starting);
    void MakeRoomFor(const ActiveTrack& starting);
    void AdvanceFades(double seconds);
    void StopFadedOut();

    Logger& Log;
    AudioService& Service;
    AsyncTaskQueue& Tasks;
    const CompressedClipCache& Clips;
    const DataAssetCache& Tracks;

    DataAssetHandle Chosen{}; // may still be decoding
    std::vector<ActiveTrack> Active;
    std::vector<DataAssetHandle> Skipped; // still wanted, but ended or not playable
    RepeatedFailureLog NoVoice;
};
