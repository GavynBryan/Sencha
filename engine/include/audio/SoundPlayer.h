#pragma once

#include <assets/data/DataAssetHandle.h>
#include <audio/AudioVoice.h>
#include <core/logging/RepeatedFailureLog.h>
#include <ecs/EntityId.h>
#include <math/DistanceFalloff.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class AudioClipCache;
class AudioService;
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
};

// Plays sounds as their definitions say, and keeps each one where it belongs as it and the
// listener move. Main thread only. Docs: docs/audio/sound-definitions.md.
class SoundPlayer
{
public:
    // Everything given outlives it.
    SoundPlayer(LoggingProvider& logging, AudioService& service, const AudioClipCache& clips,
                const DataAssetCache& definitions);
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
    // False when it is too far away to hear at any volume, and once it has ended.
    [[nodiscard]] bool IsInReach(VoiceId voice) const;
    // True when it is certain that it could not be heard from the listener, were it to play.
    [[nodiscard]] bool WouldBeOutOfReach(const World& world, DataAssetHandle sound, const SoundStart& start) const;
    // The mix state of every sound in reach that has one, repeats and all.
    void AppendMixStates(std::vector<DataAssetHandle>& held) const;
    // The longest it can last, played once at normal speed; 0 when no clip is loaded.
    [[nodiscard]] float LongestSeconds(DataAssetHandle sound) const;

    // Once a frame, once the frame's view is known. With no listener the last one stands, as
    // when the window is minimised; before the first, a sound that fades is silent.
    void Update(const World& world, const Transform3f* listener, double presentationAlpha, double wallDeltaSeconds);

private:
    struct PlayingSound
    {
        VoiceId Voice{};
        DataAssetHandle Sound{};
        std::optional<DistanceFalloff> Falloff{};
        DataAssetHandle HeldMixState{};
        EntityId Target{};
        std::optional<Vec3d> LastPlace{};
        float Gain = 1.0f; // before distance
        float Pitch = 1.0f; // before the actor's time
        bool OnActorTime = false;
        float ActorSpeed = 1.0f;
        bool Looping = false;
        bool InReach = true;
    };

    struct SoundHistory
    {
        double StartedAt = 0.0;
        std::size_t Variation = 0;
    };

    [[nodiscard]] const SoundDefinition* DefinitionOf(DataAssetHandle sound) const;
    // Again each frame, so a change made while the game runs is heard at once.
    void FollowDefinition(const SoundDefinition& definition, PlayingSound& playing) const;
    // Its target's place, and the speed of its time. A target that has gone leaves both as they were.
    void FollowTarget(const World& world, PlayingSound& playing) const;
    [[nodiscard]] SoundPlacement PlacementOf(const PlayingSound& playing) const;
    // Invalid when there is room. Nothing when all there are matter as much: loops, or
    // sounds in reach while the new one is not.
    [[nodiscard]] std::optional<VoiceId> VoiceToReplace(const PlayingSound& starting, std::uint32_t mostAtOnce) const;
    void ForgetUnloaded();
    VoiceId Refuse(std::string_view path, std::string_view reason);

    Logger& Log;
    AudioService& Service;
    const AudioClipCache& Clips;
    const DataAssetCache& Definitions;

    std::vector<PlayingSound> Playing; // oldest first
    std::unordered_map<DataAssetHandle, SoundHistory> LastPlayed;
    std::optional<Transform3f> Listener;
    double PresentationAlpha = 0.0;
    double Now = 0.0;
    std::uint64_t Seed = 0;
    std::unordered_map<std::string, RepeatedFailureLog> Unplayable; // by path, while it fails
};
