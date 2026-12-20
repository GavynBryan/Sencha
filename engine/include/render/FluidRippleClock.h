#pragma once

#include <render/FluidImpulses.h>

#include <cstdint>
#include <span>

// Which steps of the waves on fluids a frame owes. The waves move in steps of one length whatever the
// frame rate, and a frame shows them partway through the last. Still water owes none.
class FluidRippleClock
{
public:
    static constexpr double kStepSeconds = 1.0 / 60.0;
    // Past this a slow frame's waves fall behind rather than make it slower.
    static constexpr std::uint32_t kMostSteps = 4;
    // After the last impulse the waves fade, and are then still.
    static constexpr double kFadesAfter = 4.0;
    static constexpr double kStillAfter = 5.0;

    struct Owed
    {
        std::uint32_t Steps = 0;
        // Counted from the simulation's start: the last step, and the one after which its impulses count,
        // which is where the frame before ended if the waves go on from that.
        std::int64_t Last = 0;
        std::int64_t Before = 0;
        // The first step begins from still water.
        bool FromStill = false;
        // How far into the last step the frame is, from 0 to 1.
        float Into = 0.0f;
        // How much of the waves' height is left: 0 for still water, with nothing to draw.
        float Shown = 0.0f;
    };

    [[nodiscard]] Owed Advance(double seconds, std::span<const FluidImpulse> impulses);
    // The waves are gone: the next impulse begins from still water.
    void Forget() { Moving = false; }

private:
    std::int64_t Step = -1;
    double StirredAt = 0.0;
    bool Moving = false;
};

// Whether an impulse falls after step `before` and by step `step`.
[[nodiscard]] bool FallsWithin(const FluidImpulse& impulse, std::int64_t before, std::int64_t step);
