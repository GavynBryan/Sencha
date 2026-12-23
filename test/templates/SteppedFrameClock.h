#pragma once

#include <app/Engine.h>

#include <chrono>
#include <cstdint>

// Every frame then lasts exactly as long as it would on a machine that keeps up, however late it is drawn.
// Call before the engine runs.
inline void StepEachFrameBy(Engine& engine, double framesPerSecond)
{
    using Clock = TimeService::Clock;
    engine.Runtime().GetWallClock().SetNowSource([framesPerSecond, frame = std::uint64_t{ 0 }]() mutable {
        const std::chrono::duration<double> since{ static_cast<double>(frame++) / framesPerSecond };
        return Clock::time_point{ std::chrono::duration_cast<Clock::duration>(since) };
    });
}
