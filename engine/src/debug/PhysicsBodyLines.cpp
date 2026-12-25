#include <debug/PhysicsBodyLines.h>

#include <app/GameContexts.h>
#include <camera/PresentedFrame.h>
#include <core/logging/ReachedLimits.h>
#include <debug/DebugLines.h>
#include <math/geometry/3d/WireShapes.h>

#include <algorithm>

namespace
{
constexpr int kSegmentsPerTurn = 12;
const Aabb3d kEverywhere(Vec3d(-1.0e6f, -1.0e6f, -1.0e6f), Vec3d(1.0e6f, 1.0e6f, 1.0e6f));

Vec4 Dimmed(const Vec4& color)
{
    return { color.X * 0.4f, color.Y * 0.4f, color.Z * 0.4f, color.W };
}

template <typename Emit>
void EmitPrimitive(const CollisionShape& shape, const Emit& emit)
{
    if (shape.Type == CollisionShapeType::Box)
        EmitBoxEdges(shape.Center, shape.Orientation, shape.HalfExtents, emit);
    else
        EmitCapsuleEdges(shape.Center, shape.Orientation, shape.Radius,
                         shape.Type == CollisionShapeType::Capsule ? shape.HalfHeight : 0.0f, kSegmentsPerTurn, emit);
}

std::size_t LinesOf(const CollisionShape& shape)
{
    std::size_t lines = 0;
    EmitPrimitive(shape, [&](const Vec3d&, const Vec3d&) { ++lines; });
    return lines;
}

Vec3d EyeOf(const World& world)
{
    const PresentedFrame* frame = TryPresentedFrame(world);
    return frame != nullptr && frame->Valid ? frame->View.Pose.Position : Vec3d::Zero();
}
} // namespace

PhysicsBodyLinesSystem::PhysicsBodyLinesSystem(ConsoleRegistry& console, const PhysicsWorld& physics, Logger* log)
    : Simulation(physics)
    , Log(log)
    , Lines(&console, { .CVar = "physics.debug.draw",
                        .Channel = "physics",
                        .Owner = "physics",
                        .Help = "Draws the spheres, boxes and capsules of every physics body: static grey, kinematic "
                                "blue, dynamic green, sensors magenta, characters and their parts orange. Dark is a "
                                "body asleep, or a character's shape that shots pass." })
{
}

void PhysicsBodyLinesSystem::FrameUpdate(FrameUpdateContext& ctx)
{
    DebugLineList* lines = Lines.Begin(ctx.Entities);
    if (lines == nullptr)
        return;
    Found.clear();
    CollectBodyPrimitives(Simulation, kEverywhere, Found);
    const Vec3d eye = EyeOf(ctx.Entities);
    Nearest.clear();
    for (std::uint32_t i = 0; i < Found.size(); ++i)
        Nearest.emplace_back(CollisionShapeDistance(Found[i].Shape, eye), i);
    std::ranges::sort(Nearest);

    std::size_t drawn = 0;
    for (std::size_t room = kMostPhysicsBodyLines; drawn < Nearest.size(); ++drawn)
    {
        const BodyPrimitive& primitive = Found[Nearest[drawn].second];
        const std::size_t needed = LinesOf(primitive.Shape);
        if (needed > room)
            break;
        room -= needed;
        EmitPrimitive(primitive.Shape, [&, color = PhysicsBodyLineColor(primitive)](const Vec3d& from, const Vec3d& to) {
            lines->AddOnTop(from, to, color);
        });
    }
    LeftOutThisFrame = static_cast<std::uint32_t>(Nearest.size() - drawn);
    const ReachedLimit limit{ .Times = LeftOutThisFrame, .Limit = "The lines physics.debug.draw has",
                              .What = "shapes farthest from the eye not drawn" };
    LogReachedLimits({ &limit, 1 }, { &Overflows, 1 }, Log);
}

Vec4 PhysicsBodyLineColor(const BodyPrimitive& primitive)
{
    if (primitive.Role == BodyPrimitiveRole::Sensor)
        return { 0.9f, 0.2f, 0.9f, 1.0f };
    if (primitive.Role == BodyPrimitiveRole::Character)
    {
        const Vec4 color{ 1.0f, 0.55f, 0.1f, 1.0f };
        return (primitive.Collision.Meets & CollisionChannels::Shot) != 0 ? color : Dimmed(color);
    }
    if (primitive.Motion == BodyMotion::Static)
        return { 0.6f, 0.6f, 0.6f, 1.0f };
    if (primitive.Motion == BodyMotion::Kinematic)
        return { 0.25f, 0.55f, 1.0f, 1.0f };
    const Vec4 color{ 0.2f, 0.9f, 0.3f, 1.0f };
    return primitive.Asleep ? Dimmed(color) : color;
}
