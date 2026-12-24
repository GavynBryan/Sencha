#include <app/DecalMarkCommands.h>

#include <app/Engine.h>
#include <app/RuntimeContent.h>
#include <assets/runtime/RuntimeAssets.h>
#include <camera/PresentedFrame.h>
#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleService.h>
#include <participant/LocalControl.h>
#include <physics/LinkedPhysicsQueries.h>
#include <physics/PhysicsStepSystem.h>
#include <render/decal_marks/DecalMarkDefinition.h>
#include <render/decal_marks/DecalMarks.h>
#include <zone/ResolvedLinks.h>

#include <array>
#include <format>
#include <span>
#include <string>

namespace
{
constexpr float kFarthestLookMetres = 1000.0f;

RaycastHit WhatThePlayerLooksAt(const World& world, PhysicsStepSystem& physics, const PresentedFrame& frame)
{
    const std::array<EntityId, 1> self{ LocalControlSubjectOf(world) };
    const Transform3f& eye = frame.View.Pose;
    return RaycastThroughLinks(PhysicsQueries(physics.GetSimulation()), ActiveLinksOf(world),
                               physics.GetCharacterMovers().LocalCollision(), eye.Position, eye.Forward(),
                               kFarthestLookMetres, { .IncludeTriggers = false, .IgnoreEntities = self })
        .Hit;
}

ConsoleResult LeaveMarkWhereThePlayerLooks(Engine& engine, const std::string& path)
{
    World& world = engine.World().Entities();
    DecalMarks* marks = world.TryGetResource<DecalMarks>();
    const PresentedFrame* frame = TryPresentedFrame(world);
    PhysicsStepSystem* physics = engine.Schedule().Get<PhysicsStepSystem>();
    if (marks == nullptr || frame == nullptr || !frame->Valid || physics == nullptr)
        return ConsoleResult::Failed("nothing is on screen to leave a mark on");

    RuntimeAssets& assets = engine.Content().Assets();
    const AssetLease lease = assets.Assets.LoadLease(path, AssetType::Data);
    const auto* mark =
        assets.DataAssets.TryGet<DecalMarkDefinition>(DataAssetHandle::FromToken(lease.OpaqueToken()), kDecalMarkType);
    if (mark == nullptr)
        return ConsoleResult::Failed(std::format("'{}' is not a {}", path, kDecalMarkType));

    const RaycastHit hit = WhatThePlayerLooksAt(world, *physics, *frame);
    if (!hit.Hit)
        return ConsoleResult::Failed("the player looks at nothing solid");
    const DecalMarkPlace place{
        .Point = hit.Point, .Normal = hit.Normal, .Target = hit.Entity, .Seed = frame->FrameIndex
    };
    switch (LeaveDecalMark(*marks, assets.Materials, *mark, place))
    {
        case DecalMarkAnswer::Waiting: break;
        case DecalMarkAnswer::TooManyWaiting:
            return ConsoleResult::Failed("too many marks wait to land already");
        case DecalMarkAnswer::NotADecalMaterial:
            return ConsoleResult::Failed(std::format("the material '{}' is not a decal's", mark->Material));
    }
    ConsoleResult result;
    result.Info(std::format("left at {:.2f} {:.2f} {:.2f}", hit.Point.X, hit.Point.Y, hit.Point.Z));
    return result;
}
} // namespace

void RegisterDecalMarkCommands(ConsoleService& console, Engine& engine)
{
    console.Registry().RegisterCommand({
        .Name = "decals.leave",
        .Owner = "engine",
        .Usage = "decals.leave <decal.mark asset>",
        .Help = "Leave a mark, such as a bullet hole, on what the player looks at.",
        .Examples = { "decals.leave asset://marks/bullet_hole.sdata" },
        .Flags = ConsoleCommandFlags::Developer,
        .RequiredPhase = ConsolePhase::GameLoaded,
        .Callback = [&engine](ConsoleExecutionContext&, std::span<const std::string> args) {
            return args.size() == 1 ? LeaveMarkWhereThePlayerLooks(engine, args[0])
                                    : ConsoleResult::WrongArguments("usage: decals.leave <decal.mark asset>");
        },
    });
}
