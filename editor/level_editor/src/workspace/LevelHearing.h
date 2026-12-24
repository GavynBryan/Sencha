#pragma once

#include "hearing/SoundAudition.h"
#include "notices/NoticeQueue.h"
#include "project/PublishedAcoustics.h"

#include <core/config/AudioConfig.h>
#include <spatial/acoustic/AcousticQuery.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class EditorWorkspace;

// Keeps the open level's acoustics to be drawn, marks how the selected objects are heard, and plays their sounds. What
// it is given outlives it.
class LevelHearing
{
public:
    struct Services
    {
        LoggingProvider& Logging;
        AsyncTaskQueue& Tasks;
        const AudioClipCache& Clips;
        const DataAssetCache& Definitions;
        NoticeQueue& Notices;
    };

    LevelHearing(const Services& services, EditorWorkspace& workspace, EngineAudioConfig gameAudio);

    // Plays the sounds of the selected objects, or stops when it is playing. They start once the level's acoustics
    // are read.
    void TogglePlaying();
    void StopPlaying();
    // Waiting to start counts.
    [[nodiscard]] bool IsPlaying() const;
    [[nodiscard]] const SoundAudition* Audition() const { return Player.get(); }

    // Whether Update needs to be told what the level's last cook published.
    [[nodiscard]] bool NeedsAcoustics() const;
    // Once a frame while the level shows: `published` and `serial` as CookSession gives them.
    void Update(const std::optional<CookSession::Publication>& published, std::uint64_t serial, double seconds);
    // Null while they are not to be drawn.
    [[nodiscard]] PublishedAcoustics::Lines DrawnAcoustics() const;

private:
    void FollowAcoustics(const std::optional<CookSession::Publication>& published, std::uint64_t serial);
    void MarkSelected();
    void StartWaiting();
    // Listen From Here where that is set, and otherwise the perspective camera.
    [[nodiscard]] Transform3f ListenerPose() const;
    // Posts a note that has changed since `last`, which it becomes.
    void SayWhenNew(std::string note, NoticeTone tone, std::string& last);

    Services Shared;
    EditorWorkspace& Workspace;
    EngineAudioConfig GameAudio;
    PublishedAcoustics Acoustics;
    std::string AcousticsNote; // the last one said
    std::string HearingNote;   // the last one said
    AcousticQuery MarkQuery;
    std::unique_ptr<SoundAudition> Player; // from the first sound on: it opens a device
    std::vector<AuditionedSound> Waiting;
    // EditorDocument::Instance of the level last played in. Its acoustics are kept from one sound to the next.
    std::optional<std::uint64_t> LastPlayedLevel;
};
