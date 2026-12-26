#pragma once

#include <authored/AuthoredAnnotations.h>
#include <ecs/LeaseOwner.h>

#include <cstdint>
#include <limits>

class FixedSimulationLoop;
struct VerbInvocation;

// Seconds to rise to full strength, stay there, and fall back, each on a
// smoothstep ramp. A held effect stays at full strength until let go, then
// releases; Hold applies only to one that is not held.
struct SENCHA_RECORD EffectEnvelope
{
    SENCHA_FIELD("attack") SENCHA_LABEL("Attack") SENCHA_TOOLTIP("Rising to full strength.")
    SENCHA_UNITS("s") SENCHA_MIN(0) SENCHA_OPTIONAL
    float Attack = 0.0f;

    SENCHA_FIELD("hold") SENCHA_LABEL("Hold") SENCHA_TOOLTIP("At full strength, when not held by a lease.")
    SENCHA_UNITS("s") SENCHA_MIN(0) SENCHA_OPTIONAL
    float Hold = 0.0f;

    SENCHA_FIELD("release") SENCHA_LABEL("Release") SENCHA_TOOLTIP("Falling back to nothing.")
    SENCHA_UNITS("s") SENCHA_MIN(0) SENCHA_OPTIONAL
    float Release = 0.0f;

    friend bool operator==(const EffectEnvelope&, const EffectEnvelope&) = default;
};

[[nodiscard]] bool IsValidEffectEnvelope(const EffectEnvelope& envelope);

// The shortest a rise or fade may be under reduced flashing, in seconds.
inline constexpr float kReducedFlashingRampSeconds = 0.25f;

[[nodiscard]] EffectEnvelope WithoutSuddenRamps(EffectEnvelope envelope);

// Presentation time on the fixed clock: the ticks completed plus how far this
// frame sits past them. A suspended simulation stops both, so effects pause
// with it, and nothing here depends on the frame rate.
struct PresentationClock
{
    std::uint64_t Tick = 0;
    double Alpha = 0.0;
    double TickSeconds = 1.0 / 60.0;

    [[nodiscard]] static PresentationClock At(const FixedSimulationLoop& clock, double presentationAlpha);
    // The moment an effect begun by `tick` is zero seconds old.
    [[nodiscard]] static PresentationClock JustAfter(std::uint64_t tick, double tickSeconds);
    [[nodiscard]] double Seconds() const { return (static_cast<double>(Tick) + Alpha) * TickSeconds; }
};

// When one presented effect started, when it lets go, and which lease holds it.
struct EffectTiming
{
    static constexpr double kHeld = std::numeric_limits<double>::infinity();

    EffectEnvelope Envelope;
    // The tick whose presentation started it.
    std::uint64_t StartTick = 0;
    // Seconds after the start at which the release begins.
    double ReleaseAt = kHeld;
    LeaseOwner Holder;

    [[nodiscard]] static EffectTiming Once(const EffectEnvelope& envelope, std::uint64_t tick);
    [[nodiscard]] static EffectTiming Held(const EffectEnvelope& envelope, std::uint64_t tick, LeaseOwner holder);

    [[nodiscard]] double Elapsed(const PresentationClock& now) const;
    // Lets go as of the end of `tick`; a later release than one already begun is ignored.
    void ReleaseAfter(std::uint64_t tick, double tickSeconds);
    // How far through the rise it is, at one pace. It stands still once let go.
    [[nodiscard]] double Progress(double elapsed) const;
    // How much of the rise is done, on its ramp.
    [[nodiscard]] float Risen(double elapsed) const;
    // How much of the release is still to come.
    [[nodiscard]] float Remaining(double elapsed) const;
    [[nodiscard]] float Level(double elapsed) const { return Risen(elapsed) * Remaining(elapsed); }
    [[nodiscard]] bool Expired(double elapsed) const;
};

// The tick an effect starts or releases at: the invocation's, or, from a
// producer on the frame clock, the tick in progress.
[[nodiscard]] std::uint64_t EffectTickOf(const VerbInvocation& invocation, const FixedSimulationLoop& clock);

#if !defined(SENCHA_CODEGEN)
#  include <presentation/EffectTiming.sencha.h>
#endif
