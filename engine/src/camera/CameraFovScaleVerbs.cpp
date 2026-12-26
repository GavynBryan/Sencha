#include <camera/CameraFovScaleVerbs.h>

#include <presentation/EffectTiming.h>
#include <camera/CameraFovScale.h>
#include <ecs/World.h>
#include <time/SimClock.h>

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
    if (CameraFovScaleState* state = Entities->TryGetResource<CameraFovScaleState>())
        state->Release(invocation.Owner, EffectTickOf(invocation, *Clock), Clock->GetFixedDt());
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
                 { .Tick = tick + 1, .Alpha = 0.0, .TickSeconds = Clock->GetFixedDt() });
    return VerbAdmission::Accepted;
}
