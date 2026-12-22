#pragma once

#include <time/FrameClock.h>

#include <cmath>
#include <cstdint>

// The fewest whole ticks that last at least this long. Authored seconds are floats: 0.3 s of 0.1 s ticks is three,
// not the four its rounding error would give.
[[nodiscard]] inline std::uint64_t TicksToCover(double seconds, double tickSeconds)
{
    if (!(seconds > 0.0) || !(tickSeconds > 0.0))
        return 0;
    const double ticks = seconds / tickSeconds;
    const double nearest = std::round(ticks);
    return static_cast<std::uint64_t>(std::abs(ticks - nearest) < 1.0e-3 ? nearest : std::ceil(ticks));
}

//=============================================================================
// FixedSimulationLoop
//
// Fixed-step simulation clock. RuntimeFrameLoop decides how many fixed ticks a
// frame should run (see FixedStepScheduler); this type only owns the fixed
// delta and monotonic tick index.
//
// The main loop drives it:
//
//   TickBudget budget = runtime.ScheduleFixedTicks();
//   for (uint32_t i = 0; i < budget.TicksToRunThisFrame; ++i)
//       schedule.RunFixedLogic(sim.BeginFixedTick());
//   render(runtime.BuildPresentationFrame().Alpha);
//
// The delta never varies with frame rate: a slow frame runs more ticks, not
// longer ones. Simulation that integrates ctx.Time.DeltaSeconds is therefore
// framerate-independent and reproducible for a given tick sequence.
//=============================================================================
struct TickBudget
{
    uint32_t TicksToRunThisFrame = 0;
};

class FixedSimulationLoop
{
public:
    static constexpr double DefaultFixedDt = 1.0 / 60.0;

    explicit FixedSimulationLoop(double fixedDt = DefaultFixedDt)
        : FixedDt(fixedDt)
    {
    }

    [[nodiscard]] double GetFixedDt() const { return FixedDt; }
    [[nodiscard]] uint64_t GetTickIndex() const { return TickIndex; }
    // The current tick's for zero, which a producer on the frame clock sends.
    [[nodiscard]] FixedSimTime TimeOfTick(uint64_t tick) const
    {
        return FixedSimTime{ .DeltaSeconds = FixedDt, .TickIndex = tick != 0 ? tick : TickIndex };
    }

    FixedSimTime BeginFixedTick()
    {
        return FixedSimTime{
            .DeltaSeconds = FixedDt,
            .TickIndex = TickIndex,
        };
    }

    void EndFixedTick()
    {
        ++TickIndex;
    }

    [[nodiscard]] PresentationTime BuildPresentationTime(double alpha) const
    {
        if (alpha < 0.0) alpha = 0.0;
        if (alpha > 1.0) alpha = 1.0;

        return PresentationTime{
            .DeltaSeconds = FixedDt,
            .Alpha = alpha,
            .SimulationSeconds = (static_cast<double>(TickIndex) + alpha) * FixedDt,
        };
    }

    void SetFixedTickRate(double ticksPerSecond)
    {
        if (ticksPerSecond > 0.0)
            FixedDt = 1.0 / ticksPerSecond;
    }

private:
    double FixedDt = DefaultFixedDt;
    uint64_t TickIndex = 0;
};
