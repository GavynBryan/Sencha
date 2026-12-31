#pragma once

#include <assets/data/DataAssetHandle.h>
#include <audio/AudioVoice.h>
#include <audio/ListenerRoom.h>
#include <audio/SoundPitchQuestions.h>
#include <core/logging/RepeatedFailureLog.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <spatial/acoustic/AcousticQuery.h>
#include <spatial/acoustic/ZoneAcoustics.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class AudioClipCache;
class AudioService;
class AuthoredQueryDispatcher;
class DataAssetCache;
class Logger;
class LoggingProvider;
class World;
struct SoundDefinition;
struct SoundPlacement;

struct SoundStart
{
    float Gain = 1.0f; // multiplies the definition's
    bool Looping = false;
    EntityId Target{};            // followed while it has a transform
    std::optional<Vec3d> Point{}; // where it is when it has no target to follow
    EntityId Of{};                // whose number its pitch follows; the target when not given

    [[nodiscard]] EntityId PitchAsker() const { return Of.IsValid() ? Of : Target; }
};

// Plays sounds as their definitions say, and keeps each one where it belongs, muffled by what is in
// its way, as it and the listener move. Main thread only. Docs: docs/audio/sound-definitions.md.
class SoundPlayer
{
public:
    // How many sounds a frame are asked again what is in their way. The rest go by their last answer.
    static constexpr std::size_t kMostAskedAgain = 16;

    // Everything given outlives it. `queries` answers what a pitch follows, and may be null (SoundPitchQuestions).
    SoundPlayer(LoggingProvider& logging, AudioService& service, const AudioClipCache& clips,
                const DataAssetCache& definitions, const AuthoredQueryDispatcher* queries);
    ~SoundPlayer(); // stops what it plays

    SoundPlayer(const SoundPlayer&) = delete;
    SoundPlayer& operator=(const SoundPlayer&) = delete;

    // An invalid id when it does not play. The log says so when the content is at fault, and
    // not when it was asked for too soon or there is no room.
    [[nodiscard]] VoiceId Play(const World& world, DataAssetHandle sound, const SoundStart& start = {});
    [[nodiscard]] VoiceId Play(const World& world, std::string_view path, const SoundStart& start = {});
    // Lets go of a loop: its end clip plays out where it belongs, or it fades when it has none.
    void LetGo(VoiceId voice);
    void Stop(VoiceId voice);

    [[nodiscard]] bool CanPlay() const;
    // Paused counts.
    [[nodiscard]] bool IsPlaying(VoiceId voice) const;
    // False when it is too far away or too well shut off to hear at any volume, and once it has ended.
    [[nodiscard]] bool IsInReach(VoiceId voice) const;
    // True when it is certain that it could not be heard from the listener, were it to play. Looks at
    // how far away it is, and not at what is in the way.
    [[nodiscard]] bool WouldBeOutOfReach(const World& world, DataAssetHandle sound, const SoundStart& start) const;
    // The mix state of every sound in reach that has one, repeats and all.
    void AppendMixStates(std::vector<DataAssetHandle>& held) const;
    // The longest it can last, played once at normal speed; 0 when no clip is loaded.
    [[nodiscard]] float LongestSeconds(DataAssetHandle sound) const;

    // Once a frame, once the frame's view is known. With no listener the last one stands, as
    // when the window is minimised; before the first, a sound that fades is silent.
    void Update(const World& world, const Transform3f* listener, double presentationAlpha, double wallDeltaSeconds);

private:
    struct PlayingSound;

    struct SoundHistory
    {
        double StartedAt = 0.0;
        std::size_t Variation = 0;
    };

    [[nodiscard]] const SoundDefinition* DefinitionOf(DataAssetHandle sound) const;
    void FollowListener(const Transform3f& listener);
    // Again each frame, so a change made while the game runs is heard at once.
    void FollowDefinition(const SoundDefinition& definition, PlayingSound& playing) const;
    // Its target's place, and the speed of its time. A target that has gone leaves both as they were.
    void FollowTarget(const World& world, PlayingSound& playing) const;
    // Moves its pitch `share` of the way to where what it follows has it. No answer leaves it as it was.
    void FollowPitch(const World& world, PlayingSound& playing, float share);
    // How loud it would be with nothing in the way, before its own gain.
    [[nodiscard]] float ClearGainOf(const PlayingSound& playing) const;
    // Whether it has a place, near enough to hear with nothing in the way.
    [[nodiscard]] bool CanBeMuffled(const PlayingSound& playing) const;
    [[nodiscard]] SoundPlacement PlacementOf(const PlayingSound& playing) const;
    [[nodiscard]] const AcousticZones& ZonesOf(const World& world) const;
    // Before asking about any sound: the zones or the listener may have changed.
    void StandAtListener(const World& world);
    // What is in the way of one near enough to hear. The first answer holds at once, and it moves to a later one.
    void AskWhatIsInTheWay(PlayingSound& playing, const AcousticMaterials& materials);
    // Asks about those just come near enough, and then about some of the rest in turn.
    void AskAboutAll(const AcousticMaterials& materials);
    // Invalid when there is room. Nothing when all there are matter as much: loops, or
    // sounds in reach while the new one is not.
    [[nodiscard]] std::optional<VoiceId> VoiceToReplace(const PlayingSound& starting, std::uint32_t mostAtOnce) const;
    void ForgetUnloaded();
    VoiceId Refuse(std::string_view path, std::string_view reason);

    Logger& Log;
    AudioService& Service;
    const AudioClipCache& Clips;
    const DataAssetCache& Definitions;

    SoundPitchQuestions PitchQuestions;
    std::vector<PlayingSound> Playing; // oldest first
    std::unordered_map<DataAssetHandle, SoundHistory> LastPlayed;
    std::optional<Transform3f> Listener;
    AcousticQuery Acoustics;
    ListenerRoom Room;
    const AcousticZones NoZones; // for a world that has none
    std::size_t LastAsked = 0; // of those playing
    double PresentationAlpha = 0.0;
    double Now = 0.0;
    std::uint64_t Seed = 0;
    std::unordered_map<std::string, RepeatedFailureLog> Unplayable; // by path, while it fails
};
