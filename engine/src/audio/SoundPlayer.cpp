#include <audio/SoundPlayer.h>

#include "SoundPlacement.h"

#include <assets/data/DataAssetCache.h>
#include <audio/AudioClipCache.h>
#include <audio/AudioService.h>
#include <audio/SoundDefinition.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <algorithm>
#include <memory>
#include <utility>

namespace
{
bool HasPlace(const World& world, EntityId entity)
{
    return world.IsAlive(entity)
        && (world.TryGetIfRegistered<LocalTransform>(entity) != nullptr
            || world.TryGetIfRegistered<WorldTransform>(entity) != nullptr);
}
} // namespace

SoundPlayer::SoundPlayer(LoggingProvider& logging, AudioService& service, const AudioClipCache& clips,
                         const DataAssetCache& definitions)
    : Log(logging.GetLogger<SoundPlayer>())
    , Service(service)
    , Clips(clips)
    , Definitions(definitions)
{
}

DataAssetHandle SoundPlayer::Find(std::string_view path) const
{
    return Definitions.Find(path);
}

const SoundDefinition* SoundPlayer::DefinitionOf(DataAssetHandle sound) const
{
    return Definitions.TryGet<SoundDefinition>(sound, kSoundDefinitionType);
}

VoiceId SoundPlayer::Play(const World& world, DataAssetHandle sound, const SoundStart& start)
{
    if (!CanPlay())
        return {};
    const SoundDefinition* definition = DefinitionOf(sound);
    if (definition == nullptr)
        return Refuse(sound, "it is not a loaded sound");
    const auto last = LastPlayed.find(sound);
    if (last != LastPlayed.end() && Now - last->second.StartedAt < definition->ShortestGapSeconds)
        return {};

    PlayingSound playing{ .Sound = sound,
                          .Falloff = definition->Falloff,
                          .Target = start.Target,
                          .Point = start.Point,
                          .Looping = start.Looping };
    FollowTarget(world, playing);
    if (playing.Falloff && !playing.Point)
        return Refuse(sound, "it fades with distance and was given no place");

    const SoundTake take = DrawSoundTake(
        *definition, Seed, last != LastPlayed.end() ? std::optional(last->second.Variation) : std::nullopt);
    const AudioClipHandle clip = Clips.Find(definition->Variations[take.Variation].Clip);
    std::shared_ptr<const AudioClip> samples = Clips.Share(clip);
    if (samples == nullptr)
        return Refuse(sound, "its clip is not loaded");
    if (!MakeRoomFor(sound, definition->MostAtOnce))
        return {};

    playing.Gain = take.Gain * start.Gain;
    const Level level = LevelOf(playing);
    playing.InReach = level.InReach;
    playing.Voice = Service.Play(AudioClipKey{ SlotIndex(clip) }, std::move(samples),
                                 { .Bus = definition->Bus,
                                   .Gain = level.Gain,
                                   .Pan = level.Pan,
                                   .Pitch = take.Pitch,
                                   .Priority = definition->Priority,
                                   .Looping = start.Looping });
    if (!playing.Voice.IsValid())
        return {};
    if (last == LastPlayed.end())
        ForgetUnloaded();
    LastPlayed[sound] = { .StartedAt = Now, .Variation = take.Variation };
    Playing.push_back(playing);
    return playing.Voice;
}

void SoundPlayer::Stop(VoiceId voice)
{
    Service.Stop(voice);
    std::erase_if(Playing, [&](const PlayingSound& playing) { return playing.Voice == voice; });
}

bool SoundPlayer::CanPlay() const
{
    return Service.IsValid();
}

bool SoundPlayer::IsPlaying(VoiceId voice) const
{
    return Service.GetState(voice) != VoiceState::Idle;
}

bool SoundPlayer::IsInReach(VoiceId voice) const
{
    const auto playing = std::ranges::find(Playing, voice, &PlayingSound::Voice);
    return playing != Playing.end() && playing->InReach;
}

float SoundPlayer::LongestSeconds(DataAssetHandle sound) const
{
    const SoundDefinition* definition = DefinitionOf(sound);
    if (definition == nullptr)
        return 0.0f;
    float longest = 0.0f;
    for (const SoundVariation& variation : definition->Variations)
        if (const AudioClip* clip = Clips.Get(Clips.Find(variation.Clip)); clip != nullptr && clip->IsValid())
            longest = std::max(longest, static_cast<float>(clip->FrameCount()) / static_cast<float>(clip->SampleRate));
    return longest / definition->Pitch;
}

void SoundPlayer::Update(const World& world, const Transform3f* listener, double presentationAlpha,
                         double wallSeconds)
{
    Listener = listener != nullptr ? std::optional(*listener) : std::nullopt;
    PresentationAlpha = presentationAlpha;
    Now += wallSeconds;
    std::erase_if(Playing, [&](const PlayingSound& playing) { return !IsPlaying(playing.Voice); });
    for (PlayingSound& playing : Playing)
    {
        // Read again, so a falloff changed while the game runs is heard at once.
        if (const SoundDefinition* definition = DefinitionOf(playing.Sound))
            playing.Falloff = definition->Falloff;
        FollowTarget(world, playing);
        const Level level = LevelOf(playing);
        playing.InReach = level.InReach;
        Service.SetGainAndPan(playing.Voice, level.Gain, level.Pan);
    }
    if (const auto ended = Unplayable.EndPeriod())
        Log.Error("{} sounds could not be played over {} frames", ended->Failures, ended->Periods);
}

void SoundPlayer::FollowTarget(const World& world, PlayingSound& playing) const
{
    if (HasPlace(world, playing.Target))
        playing.Point = PresentationPoseOf(world, playing.Target, PresentationAlpha).Position;
}

SoundPlayer::Level SoundPlayer::LevelOf(const PlayingSound& playing) const
{
    if (!playing.Falloff)
        return { .Gain = playing.Gain };
    if (!Listener || !playing.Point)
        return { .InReach = false };
    const SoundPlacement placement = PlaceSound(*Listener, *playing.Point, *playing.Falloff);
    return { .Gain = playing.Gain * placement.Gain, .Pan = placement.Pan, .InReach = placement.Gain > 0.0f };
}

bool SoundPlayer::MakeRoomFor(DataAssetHandle sound, std::uint32_t mostAtOnce)
{
    if (mostAtOnce == 0 || std::ranges::count(Playing, sound, &PlayingSound::Sound) < mostAtOnce)
        return true;
    const auto oldest = std::ranges::find_if(
        Playing, [&](const PlayingSound& playing) { return playing.Sound == sound && !playing.Looping; });
    if (oldest == Playing.end())
        return false;
    Stop(oldest->Voice);
    return true;
}

void SoundPlayer::ForgetUnloaded()
{
    std::erase_if(LastPlayed, [&](const auto& played) { return DefinitionOf(played.first) == nullptr; });
}

VoiceId SoundPlayer::Refuse(DataAssetHandle sound, std::string_view reason)
{
    if (Unplayable.Record())
        Log.Error("cannot play '{}': {}", Definitions.GetName(sound), reason);
    return {};
}
