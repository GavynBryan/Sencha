#include <debug/GravityFrameLines.h>

#include <app/GameContexts.h>
#include <core/console/CVarRead.h>
#include <core/console/ConsoleRegistry.h>
#include <debug/DebugLines.h>
#include <ecs/World.h>
#include <world/GravityFrame.h>
#include <world/transform/TransformComponents.h>

#include <string>
#include <string_view>
#include <utility>

namespace
{
    constexpr std::string_view kDebugDrawCVar = "gravity.debug.draw";
    constexpr std::string_view kDebugChannel = "gravity";
    const Vec4 kUpColor{ 0.75f, 0.45f, 1.0f, 1.0f };
    constexpr float kUpLength = 1.5f;
    constexpr float kMarkerSize = 0.1f;
}

GravityFrameLinesSystem::GravityFrameLinesSystem(ConsoleRegistry& console)
    : Console(console)
{
    console.RegisterCVar({
        .Name = std::string(kDebugDrawCVar),
        .Owner = "world",
        .Type = CVarType::Bool,
        .DefaultValue = false,
        .CurrentValue = false,
        .Help = "Draws a line up from the middle of each entity whose gravity is not the world's, a cross at its end.",
        .Source = { "world" },
    });
}

void GravityFrameLinesSystem::FrameUpdate(FrameUpdateContext& ctx)
{
    const bool draw = ReadCVarBool(&Console, kDebugDrawCVar, false);
    if (!draw && !Drawing)
        return;
    World& world = ctx.Entities;
    if (!world.HasResource<DebugLineChannels>())
        world.AddResource<DebugLineChannels>();
    DebugLineChannels& channels = world.GetResource<DebugLineChannels>();
    DebugLineList& lines = channels.Lines(channels.Channel(kDebugChannel));
    lines.Clear();
    Drawing = draw;
    if (!draw || !world.IsRegistered<GravityFrame>())
        return;
    std::as_const(world).ForEachComponent<GravityFrame>([&](EntityId entity, const GravityFrame& frame) {
        const WorldTransform* pose = std::as_const(world).TryGetIfRegistered<WorldTransform>(entity);
        if (pose == nullptr || FallsAsTheWorldDoes(frame))
            return;
        const Vec3d tip = pose->Value.Position + GravityIn(Gravity{}, frame).Up * kUpLength;
        lines.AddOnTop(pose->Value.Position, tip, kUpColor);
        AppendMarker(lines, tip, kMarkerSize, kUpColor);
    });
}
