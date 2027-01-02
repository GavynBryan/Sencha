#include "GroupFormation.h"

#include "PhysicsWorldImpl.h"

#include <physics/PhysicsWorld.h>

GroupFormation::GroupFormation(const PhysicsWorld& world, PhysicsBodyId leader)
    : Leader(leader)
{
    const BodyGroup group = world.GroupOfBody(leader);
    if (group.Others.empty())
        return;
    const BodyTransform from = world.GetBodyTransform(leader);
    const Quatf toLeader = from.Rotation.Conjugate();
    const Vec3d linear = world.GetLinearVelocity(leader);
    const Vec3d angular = world.GetAngularVelocity(leader);
    Others.reserve(group.Others.size());
    for (const PhysicsBodyId body : group.Others)
    {
        const BodyTransform pose = world.GetBodyTransform(body);
        Others.push_back({ .Body = body,
                           .Pose = { toLeader.RotateVector(pose.Position - from.Position), toLeader * pose.Rotation },
                           .LinearVelocity = toLeader.RotateVector(world.GetLinearVelocity(body) - linear),
                           .AngularVelocity = toLeader.RotateVector(world.GetAngularVelocity(body) - angular) });
    }
}

void GroupFormation::GoTo(PhysicsWorld& world) const
{
    if (Others.empty())
        return;
    const BodyTransform to = world.GetBodyTransform(Leader);
    const Vec3d linear = world.GetLinearVelocity(Leader);
    const Vec3d angular = world.GetAngularVelocity(Leader);
    for (const Other& other : Others)
    {
        world.TeleportBody(other.Body, to.Position + to.Rotation.RotateVector(other.Pose.Position),
                           (to.Rotation * other.Pose.Rotation).Normalized());
        world.SetLinearVelocity(other.Body, linear + to.Rotation.RotateVector(other.LinearVelocity));
        world.SetAngularVelocity(other.Body, angular + to.Rotation.RotateVector(other.AngularVelocity));
    }
    // What a joint holds with is kept along the world's axes, which the group may have been turned against.
    const PhysicsWorldImpl& impl = world.Internal();
    for (const ConstraintSlot& slot : impl.Constraints)
        if (const Joint* const joint = std::get_if<Joint>(&slot.Held); joint != nullptr
            && impl.Groups.LeaderOf(joint->A) == Leader && impl.Groups.LeaderOf(joint->B) == Leader)
            joint->Backend->ResetWarmStart();
}
