#include <debug/PhysicsBodyLines.h>

#include <app/GameContexts.h>
#include <debug/DebugLines.h>
#include <math/geometry/3d/WireShapes.h>

namespace
{
constexpr int kSegmentsPerTurn = 16;
const Aabb3d kEverywhere(Vec3d(-1.0e6f, -1.0e6f, -1.0e6f), Vec3d(1.0e6f, 1.0e6f, 1.0e6f));

Vec4 Dimmed(const Vec4& color)
{
    return { color.X * 0.4f, color.Y * 0.4f, color.Z * 0.4f, color.W };
}

void AppendPrimitive(DebugLineList& lines, const CollisionShape& shape, const Vec4& color)
{
    const auto emit = [&](const Vec3d& from, const Vec3d& to) { lines.AddOnTop(from, to, color); };
    if (shape.Type == CollisionShapeType::Box)
        EmitBoxEdges(shape.Center, shape.Orientation, shape.HalfExtents, emit);
    else
        EmitCapsuleEdges(shape.Center, shape.Orientation, shape.Radius,
                         shape.Type == CollisionShapeType::Capsule ? shape.HalfHeight : 0.0f, kSegmentsPerTurn, emit);
}
} // namespace

PhysicsBodyLinesSystem::PhysicsBodyLinesSystem(ConsoleRegistry& console, const PhysicsWorld& physics)
    : Simulation(physics)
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
    for (const BodyPrimitive& primitive : Found)
        AppendPrimitive(*lines, primitive.Shape, PhysicsBodyLineColor(primitive));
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
