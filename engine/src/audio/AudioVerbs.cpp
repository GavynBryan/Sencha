#include <audio/AudioVerbs.h>

#include <audio/AudioSourceRuntime.h>
#include <core/assets/AssetRef.h>
#include <ecs/World.h>

#include <algorithm>
#include <utility>

AudioOperations::~AudioOperations()
{
    if (SoundPlayer* sounds = Sounds())
        for (const auto& [owner, voice] : Loops)
            sounds->Stop(voice);
}

SoundPlayer* AudioOperations::Sounds() const
{
    const AudioSourceRuntime* runtime = Entities->TryGetResource<AudioSourceRuntime>();
    return runtime != nullptr ? runtime->Sounds : nullptr;
}

VoiceId AudioOperations::Start(AuthoredDataRef sound, const SoundStart& start, VerbAdmission& admission)
{
    SoundPlayer* sounds = Sounds();
    if (sounds == nullptr)
    {
        admission = VerbAdmission::Unavailable;
        return {};
    }
    const VoiceId voice = sounds->Play(*Entities, sounds->Find(sound.Reference->Path), start);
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
            sounds->Stop(loop.second);
        return true;
    });
    return VerbAdmission::Accepted;
}

void AudioOperations::Sweep()
{
    SoundPlayer* sounds = Sounds();
    std::erase_if(Loops, [&](const std::pair<LeaseOwner, VoiceId>& loop) {
        if (Entities->IsAlive(loop.first.Entity))
            return false;
        if (sounds != nullptr)
            sounds->Stop(loop.second);
        return true;
    });
}
