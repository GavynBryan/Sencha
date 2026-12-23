#include <debug/GravityFrameLines.h>

#include <app/GameContexts.h>
#include <debug/DebugLines.h>
#include <ecs/World.h>
#include <world/GravityFrame.h>
#include <world/transform/TransformComponents.h>

#include <utility>

namespace
{
    const Vec4 kUpColor{ 0.75f, 0.45f, 1.0f, 1.0f };
    constexpr float kUpLength = 1.5f;
    constexpr float kMarkerSize = 0.1f;
}

GravityFrameLinesSystem::GravityFrameLinesSystem(ConsoleRegistry& console)
    : Lines(&console, { .CVar = "gravity.debug.draw",
                        .Channel = "gravity",
                        .Owner = "world",
                        .Help = "Draws a line up from the middle of each entity whose gravity is not the world's, a cross "
                                "at its end." })
{
}

void GravityFrameLinesSystem::FrameUpdate(FrameUpdateContext& ctx)
{
    World& world = ctx.Entities;
    DebugLineList* lines = Lines.Begin(world);
    if (lines == nullptr || !world.IsRegistered<GravityFrame>())
        return;
    std::as_const(world).ForEachComponent<GravityFrame>([&](EntityId entity, const GravityFrame& frame) {
        const WorldTransform* pose = std::as_const(world).TryGetIfRegistered<WorldTransform>(entity);
        if (pose == nullptr || FallsAsTheWorldDoes(frame))
            return;
        const Vec3d tip = pose->Value.Position + GravityIn(Gravity{}, frame).Up * kUpLength;
        lines->AddOnTop(pose->Value.Position, tip, kUpColor);
        AppendMarker(*lines, tip, kMarkerSize, kUpColor);
    });
}
