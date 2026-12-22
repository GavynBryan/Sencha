#include <audio/SoundPlayer.h>

#include "SoundPlacement.h"
#include "mix/SoundClips.h"

#include <assets/data/DataAssetCache.h>
#include <audio/AudioClipCache.h>
#include <audio/AudioService.h>
#include <audio/SoundDefinition.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <time/ActorTime.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/PresentationPose.h>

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

SharedSoundClips ShareClips(const AudioClipCache& clips, const SoundVariation& variation)
{
    return { .Start = clips.Share(clips.Find(variation.Start)),
             .Body = clips.Share(clips.Find(variation.Clip)),
             .End = clips.Share(clips.Find(variation.End)) };
}

// Empty when they can be played.
std::string_view WhyNotPlayable(const SoundVariation& variation, const SharedSoundClips& clips)
{
    const bool startMissing = clips.Start == nullptr && !variation.Start.empty();
    const bool endMissing = clips.End == nullptr && !variation.End.empty();
    if (clips.Body == nullptr || startMissing || endMissing)
        return "one of its clips is not loaded";
    if (!clips.View().IsPlayable())
        return "its start, clip and end must be mono or stereo, and alike in that and in sample rate";
    return {};
}

float SecondsOf(const AudioClip* clip)
{
    return clip != nullptr && clip->IsValid()
        ? static_cast<float>(clip->FrameCount()) / static_cast<float>(clip->SampleRate)
        : 0.0f;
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
                          .Target = start.Target,
                          .LastPlace = start.Point,
                          .Looping = start.Looping };
    FollowDefinition(*definition, playing);
    FollowTarget(world, playing);
    if (playing.Falloff && !playing.LastPlace)
        return Refuse(Definitions.GetName(sound), "it fades with distance and has no point, nor a target with a transform");

    const SoundTake take = DrawSoundTake(
        *definition, Seed, last != LastPlayed.end() ? std::optional(last->second.Variation) : std::nullopt);
    const SoundVariation& variation = definition->Variations[take.Variation];
    SharedSoundClips clips = ShareClips(Clips, variation);
    if (const std::string_view reason = WhyNotPlayable(variation, clips); !reason.empty())
        return Refuse(Definitions.GetName(sound), reason);

    playing.Gain = take.Gain * start.Gain;
    playing.Pitch = take.Pitch;
    const SoundPlacement placement = PlacementOf(playing);
    playing.InReach = placement.Gain > 0.0f;
    const std::optional<VoiceId> replaced = VoiceToReplace(playing, definition->MostAtOnce);
    if (!replaced)
        return {};
    playing.Voice = Service.Play(AudioClipKey{ SlotIndex(Clips.Find(variation.Clip)) }, std::move(clips.Body),
                                 { .Bus = definition->Bus,
                                   .Gain = playing.Gain * placement.Gain,
                                   .Pan = placement.Pan,
                                   .Pitch = playing.Pitch * playing.ActorSpeed,
                                   .Priority = definition->Priority,
                                   .Looping = start.Looping,
                                   .Replaces = *replaced,
                                   .Start = std::move(clips.Start),
                                   .End = std::move(clips.End) });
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

void SoundPlayer::LetGo(VoiceId voice)
{
    Service.LetGo(voice);
    const auto playing = std::ranges::find(Playing, voice, &PlayingSound::Voice);
    if (playing != Playing.end())
        playing->Looping = false;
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

void SoundPlayer::AppendMixStates(std::vector<DataAssetHandle>& held) const
{
    for (const PlayingSound& playing : Playing)
        if (playing.InReach && playing.HeldMixState.IsValid() && IsPlaying(playing.Voice))
            held.push_back(playing.HeldMixState);
}

float SoundPlayer::LongestSeconds(DataAssetHandle sound) const
{
    const SoundDefinition* definition = DefinitionOf(sound);
    if (definition == nullptr)
        return 0.0f;
    float longest = 0.0f;
    for (const SoundVariation& variation : definition->Variations)
    {
        const SharedSoundClips clips = ShareClips(Clips, variation);
        longest = std::max(longest, SecondsOf(clips.Start.get()) + SecondsOf(clips.Body.get()) + SecondsOf(clips.End.get()));
    }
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
        if (const SoundDefinition* definition = DefinitionOf(playing.Sound))
            FollowDefinition(*definition, playing);
        FollowTarget(world, playing);
        const SoundPlacement placement = PlacementOf(playing);
        playing.InReach = placement.Gain > 0.0f;
        Service.SetGainPanAndPitch(playing.Voice, playing.Gain * placement.Gain, placement.Pan,
                                   playing.Pitch * playing.ActorSpeed);
    }
    std::erase_if(Unplayable, [&](auto& failing) {
        const auto ended = failing.second.EndPeriod();
        if (ended)
            Log.Error("'{}' could not be played {} times over {} frames", failing.first, ended->Failures, ended->Periods);
        return ended.has_value();
    });
}

void SoundPlayer::FollowDefinition(const SoundDefinition& definition, PlayingSound& playing) const
{
    playing.Falloff = definition.Falloff;
    playing.OnActorTime = definition.OnActorTime;
    playing.HeldMixState = definition.HeldMixState.empty() ? DataAssetHandle{} : Definitions.Find(definition.HeldMixState);
}

void SoundPlayer::FollowTarget(const World& world, PlayingSound& playing) const
{
    if (!playing.OnActorTime)
        playing.ActorSpeed = 1.0f;
    else if (world.IsAlive(playing.Target))
    {
        const ActorTime* time = world.TryGetIfRegistered<ActorTime>(playing.Target);
        playing.ActorSpeed = time != nullptr ? static_cast<float>(ActorScaleValue(time->ScaleQ16)) : 1.0f;
    }
    else if (playing.ActorSpeed <= 0.0f)
        playing.ActorSpeed = 1.0f; // or it would never end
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
