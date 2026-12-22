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

SoundPlayer::~SoundPlayer()
{
    for (const PlayingSound& playing : Playing)
        Service.Stop(playing.Voice);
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
        return Refuse(Definitions.GetName(sound), "it is not a loaded sound");
    const auto last = LastPlayed.find(sound);
    if (last != LastPlayed.end() && Now - last->second.StartedAt < definition->ShortestGapSeconds)
        return {};

    PlayingSound playing{ .Sound = sound,
                          .Falloff = definition->Falloff,
                          .Target = start.Target,
                          .LastPlace = start.Point,
                          .Looping = start.Looping };
    FollowTarget(world, playing);
    if (playing.Falloff && !playing.LastPlace)
        return Refuse(Definitions.GetName(sound), "it fades with distance and has no point, nor a target with a transform");

    const SoundTake take = DrawSoundTake(
        *definition, Seed, last != LastPlayed.end() ? std::optional(last->second.Variation) : std::nullopt);
    const AudioClipHandle clip = Clips.Find(definition->Variations[take.Variation].Clip);
    std::shared_ptr<const AudioClip> samples = Clips.Share(clip);
    if (samples == nullptr)
        return Refuse(Definitions.GetName(sound), "its clip is not loaded");

    playing.Gain = take.Gain * start.Gain;
    const SoundPlacement placement = PlacementOf(playing);
    playing.InReach = placement.Gain > 0.0f;
    const std::optional<VoiceId> replaced = VoiceToReplace(playing, definition->MostAtOnce);
    if (!replaced)
        return {};
    playing.Voice = Service.Play(AudioClipKey{ SlotIndex(clip) }, std::move(samples),
                                 { .Bus = definition->Bus,
                                   .Gain = playing.Gain * placement.Gain,
                                   .Pan = placement.Pan,
                                   .Pitch = take.Pitch,
                                   .Priority = definition->Priority,
                                   .Looping = start.Looping,
                                   .Replaces = *replaced });
    if (!playing.Voice.IsValid())
        return {};
    if (last == LastPlayed.end())
        ForgetUnloaded();
    LastPlayed[sound] = { .StartedAt = Now, .Variation = take.Variation };
    Playing.push_back(playing);
    return playing.Voice;
}

VoiceId SoundPlayer::Play(const World& world, std::string_view path, const SoundStart& start)
{
    const DataAssetHandle sound = Definitions.Find(path);
    return sound.IsValid() ? Play(world, sound, start) : Refuse(path, "it is not loaded");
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
    return longest / LowestPitch(*definition);
}

void SoundPlayer::Update(const World& world, const Transform3f* listener, double presentationAlpha,
                         double wallDeltaSeconds)
{
    if (listener != nullptr)
        Listener = *listener;
    PresentationAlpha = presentationAlpha;
    Now += wallDeltaSeconds;
    std::erase_if(Playing, [&](const PlayingSound& playing) { return !IsPlaying(playing.Voice); });
    for (PlayingSound& playing : Playing)
    {
        // Read again, so a falloff changed while the game runs is heard at once.
        if (const SoundDefinition* definition = DefinitionOf(playing.Sound))
            playing.Falloff = definition->Falloff;
        FollowTarget(world, playing);
        const SoundPlacement placement = PlacementOf(playing);
        playing.InReach = placement.Gain > 0.0f;
        Service.SetGainAndPan(playing.Voice, playing.Gain * placement.Gain, placement.Pan);
    }
    std::erase_if(Unplayable, [&](auto& failing) {
        const auto ended = failing.second.EndPeriod();
        if (ended)
            Log.Error("'{}' could not be played {} times over {} frames", failing.first, ended->Failures, ended->Periods);
        return ended.has_value();
    });
}

void SoundPlayer::FollowTarget(const World& world, PlayingSound& playing) const
{
    if (HasPlace(world, playing.Target))
        playing.LastPlace = PresentationPoseOf(world, playing.Target, PresentationAlpha).Position;
}

SoundPlacement SoundPlayer::PlacementOf(const PlayingSound& playing) const
{
    if (!playing.Falloff)
        return { .Gain = 1.0f };
    if (!Listener || !playing.LastPlace)
        return {};
    return PlaceSound(*Listener, *playing.LastPlace, *playing.Falloff);
}

bool SoundPlayer::WouldBeOutOfReach(const World& world, DataAssetHandle sound, const SoundStart& start) const
{
    const SoundDefinition* definition = DefinitionOf(sound);
    if (definition == nullptr || !Listener)
        return false;
    PlayingSound playing{ .Falloff = definition->Falloff, .Target = start.Target, .LastPlace = start.Point };
    FollowTarget(world, playing);
    return playing.LastPlace && PlacementOf(playing).Gain <= 0.0f;
}

std::optional<VoiceId> SoundPlayer::VoiceToReplace(const PlayingSound& starting, std::uint32_t mostAtOnce) const
{
    std::uint32_t count = 0;
    const PlayingSound* replaced = nullptr;
    for (const PlayingSound& playing : Playing)
    {
        if (playing.Sound != starting.Sound || !IsPlaying(playing.Voice))
            continue;
        ++count;
        const bool mattersLess = replaced == nullptr || (replaced->InReach && !playing.InReach);
        if (!playing.Looping && mattersLess)
            replaced = &playing;
    }
    if (mostAtOnce == 0 || count < mostAtOnce)
        return VoiceId{};
    if (replaced == nullptr || (replaced->InReach && !starting.InReach))
        return std::nullopt;
    return replaced->Voice;
}

void SoundPlayer::ForgetUnloaded()
{
    std::erase_if(LastPlayed, [&](const auto& played) { return DefinitionOf(played.first) == nullptr; });
}

VoiceId SoundPlayer::Refuse(std::string_view path, std::string_view reason)
{
    if (Unplayable[std::string(path)].Record())
        Log.Error("cannot play '{}': {}", path, reason);
    return {};
}
