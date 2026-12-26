#include <presentation/EffectTiming.h>

#include <authored/VerbInvocation.h>
#include <math/Smoothing.h>
#include <time/SimClock.h>

#include <algorithm>
#include <cmath>

namespace
{
bool IsDuration(float seconds)
{
    return std::isfinite(seconds) && seconds >= 0.0f;
}
} // namespace

PresentationClock PresentationClock::At(const FixedSimulationLoop& clock, double presentationAlpha)
{
    return { .Tick = clock.GetTickIndex(), .Alpha = presentationAlpha, .TickSeconds = clock.GetFixedDt() };
}

PresentationClock PresentationClock::JustAfter(std::uint64_t tick, double tickSeconds)
{
    return { .Tick = tick + 1, .Alpha = 0.0, .TickSeconds = tickSeconds };
}

bool IsValidEffectEnvelope(const EffectEnvelope& envelope)
{
    return IsDuration(envelope.Attack) && IsDuration(envelope.Hold) && IsDuration(envelope.Release);
}

EffectEnvelope WithoutSuddenRamps(EffectEnvelope envelope)
{
    envelope.Attack = std::max(envelope.Attack, kReducedFlashingRampSeconds);
    envelope.Release = std::max(envelope.Release, kReducedFlashingRampSeconds);
    return envelope;
}

EffectTiming EffectTiming::Once(const EffectEnvelope& envelope, std::uint64_t tick)
{
    return { .Envelope = envelope,
             .StartTick = tick,
             .ReleaseAt = static_cast<double>(envelope.Attack) + envelope.Hold,
             .Holder = {} };
}

EffectTiming EffectTiming::Held(const EffectEnvelope& envelope, std::uint64_t tick, LeaseOwner holder)
{
    return { .Envelope = envelope, .StartTick = tick, .ReleaseAt = kHeld, .Holder = holder };
}

double EffectTiming::Elapsed(const PresentationClock& now) const
{
    // Started by the presentation of StartTick, so it is zero once that tick has run.
    const double ticks = static_cast<double>(now.Tick) - static_cast<double>(StartTick) - 1.0 + now.Alpha;
    return std::max(0.0, ticks * now.TickSeconds);
}

void EffectTiming::ReleaseAfter(std::uint64_t tick, double tickSeconds)
{
    const double at = std::max(0.0, (static_cast<double>(tick) - static_cast<double>(StartTick)) * tickSeconds);
    ReleaseAt = std::min(ReleaseAt, at);
    Holder = {};
}

double EffectTiming::Progress(double elapsed) const
{
    if (Envelope.Attack <= 0.0f)
        return 1.0;
    return std::min(std::min(elapsed, ReleaseAt) / Envelope.Attack, 1.0);
}

float EffectTiming::Risen(double elapsed) const
{
    return static_cast<float>(SmoothStep(Progress(elapsed)));
}

float EffectTiming::Remaining(double elapsed) const
{
    if (elapsed <= ReleaseAt)
        return 1.0f;
    if (Envelope.Release <= 0.0f)
        return 0.0f;
    return static_cast<float>(1.0 - SmoothStep((elapsed - ReleaseAt) / Envelope.Release));
}

bool EffectTiming::Expired(double elapsed) const
{
    return elapsed >= ReleaseAt + Envelope.Release;
}

std::uint64_t EffectTickOf(const VerbInvocation& invocation, const FixedSimulationLoop& clock)
{
    return clock.TimeOfTick(invocation.Tick).TickIndex;
}
