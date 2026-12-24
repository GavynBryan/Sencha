#pragma once

#include <debug/DebugLineDrawing.h>
#include <physics/BodyPrimitives.h>

#include <vector>

struct FrameUpdateContext;

// Draws the primitives of every physics body under `physics.debug.draw`, coloured by what the body is
// (docs/physics/rigid-bodies.md).
class PhysicsBodyLinesSystem
{
public:
    PhysicsBodyLinesSystem(ConsoleRegistry& console, const PhysicsWorld& physics);

    void FrameUpdate(FrameUpdateContext& ctx);

private:
    const PhysicsWorld& Simulation;
    DebugLineDrawing Lines;
    std::vector<BodyPrimitive> Found;
};

[[nodiscard]] Vec4 PhysicsBodyLineColor(const BodyPrimitive& primitive);
