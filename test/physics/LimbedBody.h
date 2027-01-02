#pragma once

// An entity's body with others jointed to it, which go as one group.

#include <physics/PhysicsWorld.h>

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

struct Limb
{
    // Of its centre, from the body's and in the body's own axes.
    Vec3d At = Vec3d::Zero();
    Vec3d Half{ 0.1f, 0.1f, 0.1f };
    float Mass = 5.0f;
};

struct LimbedBody
{
    PhysicsBodyId Body{};
    std::vector<PhysicsBodyId> Limbs;
    std::vector<PhysicsConstraintId> Made; // one joint to a limb, halfway to its centre
    std::vector<Vec3d> Joints; // where, in the body's own axes and in the limb's
    std::vector<Vec3d> JointsInLimbs;

    [[nodiscard]] std::vector<PhysicsBodyId> All() const
    {
        std::vector<PhysicsBodyId> all{ Body };
        all.insert(all.end(), Limbs.begin(), Limbs.end());
        return all;
    }

    // How far apart the two halves of the joint furthest apart are.
    [[nodiscard]] float WidestJoint(const PhysicsWorld& physics) const
    {
        const auto placeOf = [&](PhysicsBodyId body, const Vec3d& local) {
            const BodyTransform pose = physics.GetBodyTransform(body);
            return pose.Position + pose.Rotation.RotateVector(local);
        };
        float widest = 0.0f;
        for (std::size_t limb = 0; limb < Limbs.size(); ++limb)
            widest = std::max(widest, Vec3d::Distance(placeOf(Body, Joints[limb]), placeOf(Limbs[limb], JointsInLimbs[limb])));
        return widest;
    }
};

// Dynamic, and slowed by nothing.
inline BodyDesc LooseBox(const Vec3d& half, const Vec3d& at, float mass, uint64_t userData)
{
    BodyDesc box;
    box.Shape = CollisionShape::MakeBox(half);
    box.Position = at;
    box.Motion = BodyMotion::Dynamic;
    box.Mass = mass;
    box.UserData = userData;
    box.LinearDamping = 0.0f;
    box.AngularDamping = 0.0f;
    return box;
}

// Turned and moving as the body is, each on a ball joint. `grouped` false leaves each body on its own.
inline LimbedBody GiveLimbs(PhysicsWorld& physics, PhysicsBodyId body, std::span<const Limb> limbs, bool grouped = true)
{
    const BodyTransform pose = physics.GetBodyTransform(body);
    LimbedBody made;
    made.Body = body;
    for (const Limb& limb : limbs)
    {
        const Vec3d from = pose.Rotation.RotateVector(limb.At);
        BodyDesc desc = LooseBox(limb.Half, pose.Position + from, limb.Mass, physics.GetUserData(body));
        desc.Rotation = pose.Rotation;
        desc.GravityScale = physics.GetGravityScale(body);
        desc.Up = physics.GetUp(body);
        const PhysicsBodyId id = physics.AddBody(desc);
        physics.SetLinearVelocity(id, physics.GetLinearVelocity(body) + physics.GetAngularVelocity(body).Cross(from));
        physics.SetAngularVelocity(id, physics.GetAngularVelocity(body));
        physics.ExcludePair(body, id);
        made.Made.push_back(physics.AddBallConstraint(
            { .A = body, .B = id, .AnchorInA = limb.At * 0.5f, .AnchorInB = limb.At * -0.5f }));
        made.Limbs.push_back(id);
        made.Joints.push_back(limb.At * 0.5f);
        made.JointsInLimbs.push_back(limb.At * -0.5f);
    }
    if (grouped)
        (void)physics.GroupBodies({ .Leader = body, .Others = made.Limbs });
    return made;
}
