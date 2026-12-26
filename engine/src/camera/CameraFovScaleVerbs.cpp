#include <camera/CameraFovScaleVerbs.h>

#include <camera/CameraFovScale.h>
#include <presentation/EffectResources.h>

VerbAdmission CameraFovScaleOperations::Pulse(const VerbInvocation& invocation, float scale, float attack, float hold,
                                              float release, std::optional<EntityId> subject)
{
    return Start(invocation, false, scale, EffectEnvelope{ .Attack = attack, .Hold = hold, .Release = release },
                 subject);
}

VerbAdmission CameraFovScaleOperations::Hold(const VerbInvocation& invocation, float scale, float attack, float hold,
                                             float release, std::optional<EntityId> subject)
{
    return Start(invocation, true, scale, EffectEnvelope{ .Attack = attack, .Hold = hold, .Release = release },
                 subject);
}

VerbAdmission CameraFovScaleOperations::EndHold(const VerbInvocation& invocation)
{
    EndHeldEffects<CameraFovScaleState>(*Entities, invocation, *Clock);
    return VerbAdmission::Accepted;
}

VerbAdmission CameraFovScaleOperations::Start(const VerbInvocation& invocation, bool held, float scale,
                                              const EffectEnvelope& envelope, std::optional<EntityId> subject)
{
    if (!IsValidEffectEnvelope(envelope))
        return VerbAdmission::InvalidArguments;
    CameraFovScaleState* state = Entities->TryGetResource<CameraFovScaleState>();
    if (state == nullptr)
        return VerbAdmission::Unavailable;
    const std::uint64_t tick = EffectTickOf(invocation, *Clock);
    state->Start({ .Timing = held ? EffectTiming::Held(envelope, tick, invocation.Owner)
                                  : EffectTiming::Once(envelope, tick),
                   .Subject = subject.value_or(EntityId{}),
                   .Scale = scale },
                 PresentationClock::JustAfter(tick, Clock->GetFixedDt()));
    return VerbAdmission::Accepted;
}
