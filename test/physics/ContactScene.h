#pragma once

#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>

#include <algorithm>
#include <cmath>
#include <vector>

// Bodies named by the entity they stand for, and what a step reported of them.
namespace ContactScene
{
inline constexpr float kDt = 1.0f / 60.0f;
inline constexpr EntityId kGround{ 1, 1 };
inline constexpr EntityId kMover{ 2, 1 };

inline BodyDesc Solid(EntityId entity, BodyMotion motion, const CollisionShape& shape, const Vec3d& position)
{
    BodyDesc desc;
    desc.Shape = shape;
    desc.Position = position;
    desc.Motion = motion;
    desc.Layer = motion == BodyMotion::Static ? CollisionLayer::Static : CollisionLayer::Moving;
    desc.UserData = PackEntity(entity);
    desc.LinearDamping = 0.0f;
    desc.AngularDamping = 0.0f;
    return desc;
}

// Its top is at y = 0.
inline BodyDesc Ground(EntityId entity = kGround)
{
    return Solid(entity, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(50.0f, 0.5f, 50.0f)),
                 Vec3d(0.0f, -0.5f, 0.0f));
}

// Half a metre to a side either way of its centre, and reporting its contacts.
inline BodyDesc Crate(const Vec3d& position, EntityId entity = kMover)
{
    BodyDesc desc = Solid(entity, BodyMotion::Dynamic, CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)), position);
    desc.ReportsContacts = true;
    return desc;
}

inline BodyDesc At(BodyDesc desc, const BodyTransform& pose)
{
    desc.Position = pose.Position;
    desc.Rotation = pose.Rotation;
    return desc;
}

inline PhysicsWorldConfig Weightless()
{
    return PhysicsWorldConfig{ .Gravity = Vec3d::Zero() };
}

inline BodyTransform Compose(const BodyTransform& parent, const BodyTransform& child)
{
    return { parent.Position + parent.Rotation.RotateVector(child.Position), parent.Rotation * child.Rotation };
}

inline float AngleBetween(const Quatf& from, const Quatf& to)
{
    const Quatf delta = from.Normalized().Inverse() * to;
    return 2.0f * std::asin(std::min(1.0f, Vec3d(delta.X, delta.Y, delta.Z).Magnitude()));
}

inline void StepTimes(PhysicsWorld& world, int ticks)
{
    for (int tick = 0; tick < ticks; ++tick)
        world.Step(kDt);
}

inline float Height(const PhysicsWorld& world, PhysicsBodyId body)
{
    return world.GetBodyTransform(body).Position.Y;
}

// The events of `ticks` steps, one after another.
inline std::vector<ContactEvent> StepEvents(PhysicsWorld& world, int ticks)
{
    std::vector<ContactEvent> events;
    for (int tick = 0; tick < ticks; ++tick)
    {
        world.Step(kDt);
        for (const ContactEvent& event : world.ContactEvents())
            events.push_back(event);
    }
    return events;
}

inline int Count(const std::vector<ContactEvent>& events, ContactTransition transition)
{
    return static_cast<int>(std::ranges::count(events, transition, &ContactEvent::Transition));
}
} // namespace ContactScene
