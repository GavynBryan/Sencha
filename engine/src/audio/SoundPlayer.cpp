#include <audio/SoundPlayer.h>

#include "SoundPlacement.h"
#include "mix/SoundClips.h"

#include <assets/data/DataAssetCache.h>
#include <attributes/AttributeFraction.h>
#include <attributes/AttributeRegistry.h>
#include <audio/AudioClipCache.h>
#include <audio/AudioService.h>
#include <audio/SoundDefinition.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <time/ActorTimeSystem.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/PresentationPose.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

struct SoundPlayer::PlayingSound
{
    VoiceId Voice{};
    DataAssetHandle Sound{};
    std::optional<DistanceFalloff> Falloff{};
    DataAssetHandle HeldMixState{};
    EntityId Target{};
    std::optional<Vec3d> LastPlace{};
    float Gain = 1.0f; // before distance
    float Pitch = 1.0f; // before the actor's time and any attribute
    bool OnActorTime = false;
    float ActorSpeed = 1.0f;
    AttributeId PitchAttribute{};
    std::optional<std::uint64_t> PitchFoundAt{}; // the definition's reload version it was looked up at
    float SemitonesAtMost = 0.0f;
    float AttributeShare = 0.0f; // as heard now
    EntityId Of{};
    bool Looping = false;
    bool InReach = true;
    std::optional<SoundObstruction> Obstruction{}; // as heard now; nothing while too far away to hear
    SoundObstruction Answer{}; // the last one asked for, which it moves to

    [[nodiscard]] float PitchNow() const
    {
        return Pitch * ActorSpeed * std::exp2(SemitonesAtMost * AttributeShare / 12.0f);
    }
};

namespace
{
// What is in the way can change at once, as when someone steps behind a wall. This is how long most of
// the change takes to hear.
constexpr float kSettleSeconds = 0.1f;
// Metres in one frame past which something has not moved but is elsewhere, as through a world link: what was in the
// way before is no guide to what is now.
constexpr float kElsewhere = 3.0f;

bool IsElsewhere(const Vec3d& before, const Vec3d& now)
{
    return Vec3d::Distance(before, now) > kElsewhere;
}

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

// Invalid when it follows none.
AttributeId PitchAttributeOf(const World& world, const SoundDefinition& sound)
{
    const AttributeRegistry* attributes = world.TryGetResource<AttributeRegistry>();
    return attributes != nullptr && sound.PitchFollows ? attributes->FindAttribute(sound.PitchFollows->Attribute)
                                                       : AttributeId{};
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
                          .Of = start.AttributeHolder(),
                          .Looping = start.Looping };
    FollowDefinition(world, *definition, playing);
    FollowTarget(world, playing);
    if (playing.Falloff && !playing.LastPlace)
        return Refuse(Definitions.GetName(sound), "it fades with distance and has no point, nor a target with a transform");

    FollowPitch(world, playing, 1.0f);

    const SoundTake take = DrawSoundTake(
        *definition, Seed, last != LastPlayed.end() ? std::optional(last->second.Variation) : std::nullopt);
    const SoundVariation& variation = definition->Variations[take.Variation];
    SharedSoundClips clips = ShareClips(Clips, variation);
    if (const std::string_view reason = WhyNotPlayable(variation, clips); !reason.empty())
        return Refuse(Definitions.GetName(sound), reason);

    playing.Gain = take.Gain * start.Gain;
    playing.Pitch = take.Pitch;
    if (ZonesOf(world).HasLinks() || CanBeMuffled(playing))
        StandAtListener(world);
    if (CanBeMuffled(playing))
        AskWhatIsInTheWay(playing, AcousticMaterialsOf(world));
    const SoundPlacement placement = PlacementOf(playing);
    playing.InReach = placement.Gain > 0.0f;
    const std::optional<VoiceId> replaced = VoiceToReplace(playing, definition->MostAtOnce);
    if (!replaced)
        return {};
    playing.Voice = Service.Play(AudioClipKey{ SlotIndex(Clips.Find(variation.Clip)) }, std::move(clips.Body),
                                 { .Bus = definition->Bus,
                                   .Gain = playing.Gain * placement.Gain,
                                   .Pan = placement.Pan,
                                   .Pitch = playing.PitchNow(),
                                   .LowPassHz = placement.LowPassHz,
                                   .RoomShare = playing.Gain * placement.RoomShare,
                                   .Priority = definition->Priority,
                                   .Looping = start.Looping,
                                   .LoopBeginsAt = take.LoopBeginsAt,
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
        FollowListener(*listener);
    PresentationAlpha = presentationAlpha;
    Now += wallDeltaSeconds;
    std::erase_if(Playing, [&](const PlayingSound& playing) { return !IsPlaying(playing.Voice); });
    for (PlayingSound& playing : Playing)
    {
        if (const SoundDefinition* definition = DefinitionOf(playing.Sound))
            FollowDefinition(world, *definition, playing);
        FollowTarget(world, playing);
    }
    // A link can bring near what is far off, and only a walk tells. So does its going.
    if (ZonesOf(world).HasLinks() || Acoustics.Walked().PassesLinks()
        || std::ranges::any_of(Playing, [this](const PlayingSound& playing) { return CanBeMuffled(playing); }))
        StandAtListener(world);
    AskAboutAll(AcousticMaterialsOf(world));
    if (Listener && Service.HasRoom())
        if (const auto room = Room.Follow(ZonesOf(world), AcousticMaterialsOf(world), Listener->Position))
            Service.SetRoom(*room);
    const float settled = 1.0f - std::exp(-static_cast<float>(wallDeltaSeconds) / kSettleSeconds);
    for (PlayingSound& playing : Playing)
    {
        if (playing.Obstruction)
            playing.Obstruction = playing.Obstruction->BlendedWith(playing.Answer, settled);
        if (playing.Looping)
            FollowPitch(world, playing, settled);
        const SoundPlacement placement = PlacementOf(playing);
        playing.InReach = placement.Gain > 0.0f;
        Service.Set(playing.Voice, { .Gain = playing.Gain * placement.Gain,
                                     .Pan = placement.Pan,
                                     .Pitch = playing.PitchNow(),
                                     .LowPassHz = placement.LowPassHz,
                                     .RoomShare = playing.Gain * placement.RoomShare });
    }
    std::erase_if(Unplayable, [&](auto& failing) {
        const auto ended = failing.second.EndPeriod();
        if (ended)
            Log.Error("'{}' could not be played {} times over {} frames", failing.first, ended->Failures, ended->Periods);
        return ended.has_value();
    });
}

void SoundPlayer::FollowListener(const Transform3f& listener)
{
    if (Listener && IsElsewhere(Listener->Position, listener.Position))
        for (PlayingSound& playing : Playing)
            playing.Obstruction.reset();
    Listener = listener;
}

void SoundPlayer::FollowDefinition(const World& world, const SoundDefinition& definition, PlayingSound& playing) const
{
    playing.Falloff = definition.Falloff;
    playing.OnActorTime = definition.OnActorTime;
    if (const std::uint64_t version = Definitions.GetReloadVersion(playing.Sound); version != playing.PitchFoundAt)
    {
        playing.PitchFoundAt = version;
        playing.PitchAttribute = PitchAttributeOf(world, definition);
        if (definition.PitchFollows && !playing.PitchAttribute.IsValid() && !LastPlayed.contains(playing.Sound))
            Log.Warn("'{}' follows '{}', which nothing declares as an attribute", Definitions.GetName(playing.Sound),
                     definition.PitchFollows->Attribute);
    }
    playing.SemitonesAtMost = definition.PitchFollows ? definition.PitchFollows->Semitones : 0.0f;
    playing.HeldMixState = definition.HeldMixState.empty() ? DataAssetHandle{} : Definitions.Find(definition.HeldMixState);
}

void SoundPlayer::FollowPitch(const World& world, PlayingSound& playing, float share) const
{
    if (!playing.PitchAttribute.IsValid())
        return;
    if (const std::optional<float> held = AttributeFraction(world, playing.Of, playing.PitchAttribute))
        playing.AttributeShare += (*held - playing.AttributeShare) * share;
}

void SoundPlayer::FollowTarget(const World& world, PlayingSound& playing) const
{
    if (!playing.OnActorTime)
        playing.ActorSpeed = 1.0f;
    else if (world.IsAlive(playing.Target))
        playing.ActorSpeed = static_cast<float>(ActorScaleNow(world, playing.Target));
    else if (playing.ActorSpeed <= 0.0f)
        playing.ActorSpeed = 1.0f; // or it would never end
    if (!HasPlace(world, playing.Target))
        return;
    const Vec3d place = PresentationPoseOf(world, playing.Target, PresentationAlpha).Position;
    if (playing.LastPlace && IsElsewhere(*playing.LastPlace, place))
        playing.Obstruction.reset();
    playing.LastPlace = place;
}

const AcousticZones& SoundPlayer::ZonesOf(const World& world) const
{
    const AcousticZones* zones = world.TryGetResource<AcousticZones>();
    return zones != nullptr ? *zones : NoZones;
}

void SoundPlayer::StandAtListener(const World& world)
{
    if (Listener)
        Acoustics.StandAt(ZonesOf(world), Listener->Position);
}

void SoundPlayer::AskWhatIsInTheWay(PlayingSound& playing, const AcousticMaterials& materials)
{
    playing.Answer = ObstructionOf(Acoustics.Ask(*playing.LastPlace, materials), Listener->Position, *playing.Falloff);
    if (!playing.Obstruction)
        playing.Obstruction = playing.Answer;
}

void SoundPlayer::AskAboutAll(const AcousticMaterials& materials)
{
    for (PlayingSound& playing : Playing)
    {
        if (!CanBeMuffled(playing))
            playing.Obstruction.reset();
        else if (!playing.Obstruction)
            AskWhatIsInTheWay(playing, materials);
    }
    std::size_t asked = 0;
    for (std::size_t passed = 0; passed < Playing.size() && asked < kMostAskedAgain; ++passed)
    {
        LastAsked = (LastAsked + 1) % Playing.size();
        if (Playing[LastAsked].Obstruction)
        {
            AskWhatIsInTheWay(Playing[LastAsked], materials);
            ++asked;
        }
    }
}

bool SoundPlayer::CanBeMuffled(const PlayingSound& playing) const
{
    return playing.Falloff && ClearGainOf(playing) > 0.0f;
}

float SoundPlayer::ClearGainOf(const PlayingSound& playing) const
{
    if (!playing.Falloff)
        return 1.0f;
    if (!Listener || !playing.LastPlace)
        return 0.0f;
    const float straight = Vec3d::Distance(Listener->Position, *playing.LastPlace);
    return ClearGainAt(*playing.Falloff, std::min(straight, Acoustics.Walked().LeastMetresByLinkTo(*playing.LastPlace)));
}

SoundPlacement SoundPlayer::PlacementOf(const PlayingSound& playing) const
{
    if (!playing.Falloff)
        return { .Gain = 1.0f, .RoomShare = 1.0f };
    if (!Listener || !playing.LastPlace)
        return {};
    return PlaceSound(*Listener, *playing.LastPlace, *playing.Falloff,
                      playing.Obstruction.value_or(SoundObstruction{}));
}

bool SoundPlayer::WouldBeOutOfReach(const World& world, DataAssetHandle sound, const SoundStart& start) const
{
    const SoundDefinition* definition = DefinitionOf(sound);
    if (definition == nullptr || !Listener)
        return false;
    PlayingSound playing{ .Falloff = definition->Falloff, .Target = start.Target, .LastPlace = start.Point };
    FollowTarget(world, playing);
    return playing.LastPlace && ClearGainOf(playing) <= 0.0f;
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
