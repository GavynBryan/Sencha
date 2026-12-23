#pragma once

#include <app/Engine.h>

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>

// Every frame then lasts what the engine's TargetFps says, however late the machine draws it.
// Call before the engine runs: a later call would measure one frame across two clocks.
inline void StepFramesAtTheTargetRate(Engine& engine)
{
    using Clock = TimeService::Clock;
    const double framesPerSecond = engine.Config().Runtime.TargetFps;
    ASSERT_GT(framesPerSecond, 0.0) << "an unpaced run has no frame length to step by";
    engine.Runtime().GetWallClock().SetNowSource([framesPerSecond, frame = std::uint64_t{ 0 }]() mutable {
        const std::chrono::duration<double> since{ static_cast<double>(frame++) / framesPerSecond };
        return Clock::time_point{ std::chrono::duration_cast<Clock::duration>(since) };
    });
}
