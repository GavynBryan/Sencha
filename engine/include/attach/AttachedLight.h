#pragma once

#include <attach/Attachment.h>
#include <presentation/EffectTiming.h>

#include <cstddef>
#include <cstdint>
#include <vector>

struct AttachedLightSettings
{
    // No peak above the steady brightness, and no sudden rise or fade.
    bool ReducedFlashing = false;
};

struct AttachedLightSpec
{
    LightAttachmentSpec Attachment;
    EffectEnvelope Envelope;
    // Starts at this multiple of the light's intensity, settling back with a
    // time constant of PulseSeconds.
    float PeakScale = 1.0f;
    float PulseSeconds = 0.0f;
};

// A World resource, local to this machine and never replicated: the lights
// bodies wear for as long as a holder asks, and their fades after. The
// attachment's own light holds the presented brightness; the authored one is
// kept here.
class AttachedLightState
{
public:
    AttachedLightSettings Settings;

    // Holding again for the same holder changes the light in place, and moves it. One still fading on the same body
    // goes on from the brightness it shows.
    AttachResult Hold(World& world, AttachedLightSpec spec, std::uint64_t tick, double tickSeconds, const LeaseOwner& holder);
    void Release(const LeaseOwner& holder, std::uint64_t tick, double tickSeconds);
    void Update(World& world, const PresentationClock& now);

    [[nodiscard]] std::size_t Count() const { return Lights.size(); }

private:
    struct Held
    {
        EntityId Entity;
        LeaseOwner LastHolder; // kept once Timing.Holder is let go
        EffectTiming Timing;
        float FromIntensity = 0.0f;
        float SteadyIntensity = 0.0f;
        float PeakScale = 1.0f;
        float PulseSeconds = 0.0f;

        [[nodiscard]] float IntensityAt(double elapsed) const;
    };

    // What it holds now, on any body, or else what still fades on `wornOn`, which another body may wear.
    [[nodiscard]] Held* FindToTakeUp(const World& world, EntityId wornOn, const LeaseOwner& holder);

    std::vector<Held> Lights;
};
