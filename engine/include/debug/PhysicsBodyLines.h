#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <debug/DebugLineDrawing.h>
#include <physics/BodyPrimitives.h>

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

class Logger;
struct FrameUpdateContext;

// About half of what every optional draw of a frame shares (docs/renderer/constraints.md).
inline constexpr std::size_t kMostPhysicsBodyLines = 12288;

// Draws the primitives of physics bodies under `physics.debug.draw`, coloured by what the body is, from the nearest
// to the eye until its lines run out (docs/physics/rigid-bodies.md).
class PhysicsBodyLinesSystem
{
public:
    PhysicsBodyLinesSystem(ConsoleRegistry& console, const PhysicsWorld& physics, Logger* log = nullptr);

    void FrameUpdate(FrameUpdateContext& ctx);

    // Of the last frame drawn: the primitives there were no lines for.
    [[nodiscard]] std::uint32_t LeftOut() const { return LeftOutThisFrame; }

private:
    const PhysicsWorld& Simulation;
    Logger* Log;
    DebugLineDrawing Lines;
    std::vector<BodyPrimitive> Found;
    // How far each of Found is from the eye, and which it is.
    std::vector<std::pair<float, std::uint32_t>> Nearest;
    RepeatedFailureLog Overflows;
    std::uint32_t LeftOutThisFrame = 0;
};

[[nodiscard]] Vec4 PhysicsBodyLineColor(const BodyPrimitive& primitive);
