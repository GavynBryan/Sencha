#include <render/FluidRippleClock.h>

#include <algorithm>
#include <cmath>

namespace
{
// Two seconds. Waves that nobody saw for longer have changed past going on from.
constexpr std::int64_t kStepsOfABreak = 120;
// The impulses still kept from before a frame that follows none.
constexpr auto kStepsKept = static_cast<std::int64_t>(FluidImpulses::kKeptSeconds / FluidRippleClock::kStepSeconds);

double SecondsAt(std::int64_t step)
{
    return static_cast<double>(step) * FluidRippleClock::kStepSeconds;
}
} // namespace

bool FallsWithin(const FluidImpulse& impulse, std::int64_t before, std::int64_t step)
{
    return impulse.At > SecondsAt(before) && impulse.At <= SecondsAt(step);
}

FluidRippleClock::Owed FluidRippleClock::Advance(double seconds, std::span<const FluidImpulse> impulses)
{
    const double steps = seconds / kStepSeconds;
    const auto now = static_cast<std::int64_t>(std::floor(steps));
    const bool follows = Step >= 0 && now >= Step && now - Step <= kStepsOfABreak;
    const std::int64_t before = follows ? Step : now - kStepsKept;
    Step = now;
    Moving = Moving && follows;

    const bool wasMoving = Moving;
    for (const FluidImpulse& impulse : impulses)
    {
        if (!FallsWithin(impulse, before, now))
            continue;
        StirredAt = Moving ? std::max(StirredAt, impulse.At) : impulse.At;
        Moving = true;
    }
    const double sinceStirred = seconds - StirredAt;
    Moving = Moving && sinceStirred < kStillAfter;
    if (!Moving)
        return {};
    const double faded = (sinceStirred - kFadesAfter) / (kStillAfter - kFadesAfter);
    return { .Steps = static_cast<std::uint32_t>(std::min<std::int64_t>(now - before, kMostSteps)),
             .Last = now,
             .Before = before,
             .FromStill = !wasMoving,
             .Into = static_cast<float>(steps - std::floor(steps)),
             .Shown = static_cast<float>(1.0 - std::clamp(faded, 0.0, 1.0)) };
}
