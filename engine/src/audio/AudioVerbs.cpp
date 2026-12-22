#include <audio/AudioVerbs.h>

#include <audio/AudioSourceRuntime.h>
#include <audio/MixFader.h>
#include <audio/MusicPlayer.h>
#include <core/assets/AssetRef.h>
#include <ecs/World.h>
#include <presentation/DataAssetHolds.h>

#include <algorithm>
#include <utility>

AudioOperations::AudioOperations(World& world)
    : Entities(&world)
    , WriterId(RegisterPresentationWriter(world, AuthoredApiDefinition<AudioOperations>::Name_HoldMix))
{
}

AudioOperations::~AudioOperations()
{
    ReleaseDataAssetsOf<MixState>(*Entities, WriterId);
    ReleaseDataAssetsOf<MusicTrack>(*Entities, WriterId);
    if (SoundPlayer* sounds = Sounds())
        for (const auto& [owner, voice] : Loops)
            sounds->Stop(voice);
}

SoundPlayer* AudioOperations::Sounds() const
{
    const AudioSourceRuntime* runtime = Entities->TryGetResource<AudioSourceRuntime>();
    return runtime != nullptr ? runtime->Sounds : nullptr;
}

const AudioSourceRuntime* AudioOperations::Heard() const
{
    const AudioSourceRuntime* runtime = Entities->TryGetResource<AudioSourceRuntime>();
    return runtime != nullptr && runtime->Sounds != nullptr && runtime->Sounds->CanPlay() ? runtime : nullptr;
}

VoiceId AudioOperations::Start(AuthoredDataRef sound, const SoundStart& start, VerbAdmission& admission)
{
    SoundPlayer* sounds = Sounds();
    if (sounds == nullptr)
    {
        admission = VerbAdmission::Unavailable;
        return {};
    }
    const VoiceId voice = sounds->Play(*Entities, sound.Reference->Path, start);
    admission = voice.IsValid() ? VerbAdmission::Accepted : VerbAdmission::Refused;
    return voice;
}

VerbAdmission AudioOperations::Play(AuthoredDataRef sound, std::optional<EntityId> target, std::optional<Vec3d> point,
                                    float gain)
{
    VerbAdmission admission = VerbAdmission::Accepted;
    (void)Start(sound, { .Gain = gain, .Target = target.value_or(EntityId{}), .Point = point }, admission);
    return admission;
}

VerbAdmission AudioOperations::Loop(const VerbInvocation& invocation, AuthoredDataRef sound,
                                    std::optional<EntityId> target, std::optional<Vec3d> point, float gain)
{
    Sweep();
    VerbAdmission admission = VerbAdmission::Accepted;
    const VoiceId voice = Start(
        sound, { .Gain = gain, .Looping = true, .Target = target.value_or(EntityId{}), .Point = point }, admission);
    if (admission == VerbAdmission::Accepted)
        Loops.emplace_back(invocation.Owner, voice);
    return admission;
}

VerbAdmission AudioOperations::EndLoop(const VerbInvocation& invocation)
{
    Sweep();
    SoundPlayer* sounds = Sounds();
    std::erase_if(Loops, [&](const std::pair<LeaseOwner, VoiceId>& loop) {
        if (loop.first != invocation.Owner)
            return false;
        if (sounds != nullptr)
            sounds->LetGo(loop.second);
        return true;
    });
    return VerbAdmission::Accepted;
}

VerbAdmission AudioOperations::HoldMix(const VerbInvocation& invocation, AuthoredDataRef state)
{
    const AudioSourceRuntime* runtime = Heard();
    if (runtime == nullptr || runtime->Mix == nullptr)
        return VerbAdmission::Unavailable;
    const DataAssetHandle found = runtime->Mix->Find(state.Reference->Path);
    if (!found.IsValid())
        return VerbAdmission::Refused;
    HoldDataAsset<MixState>(*Entities, found, { .Writer = WriterId, .Holder = invocation.Owner });
    return VerbAdmission::Accepted;
}

VerbAdmission AudioOperations::EndMix(const VerbInvocation& invocation)
{
    ReleaseDataAssetsHeldBy<MixState>(*Entities, { .Writer = WriterId, .Holder = invocation.Owner });
    return VerbAdmission::Accepted;
}

VerbAdmission AudioOperations::HoldMusic(const VerbInvocation& invocation, AuthoredDataRef track, int priority)
{
    const AudioSourceRuntime* runtime = Heard();
    if (runtime == nullptr || runtime->Music == nullptr)
        return VerbAdmission::Unavailable;
    const DataAssetHandle found = runtime->Music->Find(track.Reference->Path);
    if (!found.IsValid())
        return VerbAdmission::Refused;
    HoldDataAsset<MusicTrack>(*Entities, found, { .Writer = WriterId, .Holder = invocation.Owner }, priority);
    return VerbAdmission::Accepted;
}

VerbAdmission AudioOperations::EndMusic(const VerbInvocation& invocation)
{
    ReleaseDataAssetsHeldBy<MusicTrack>(*Entities, { .Writer = WriterId, .Holder = invocation.Owner });
    return VerbAdmission::Accepted;
}

void AudioOperations::Sweep()
{
    SoundPlayer* sounds = Sounds();
    std::erase_if(Loops, [&](const std::pair<LeaseOwner, VoiceId>& loop) {
        if (Entities->IsAlive(loop.first.Entity))
            return false;
        if (sounds != nullptr)
            sounds->LetGo(loop.second);
        return true;
    });
}
