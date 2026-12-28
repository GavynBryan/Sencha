#pragma once

// Internal Jolt-side header: what each body falls with (docs/physics/rigid-bodies.md, "A body's own gravity").

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <math/Vec.h>
#include <physics/PhysicsTypes.h>

#include <cstddef>
#include <vector>

// The backend pulls every body the World's way, by the body's gravity factor. A body whose up is another has a factor
// of zero there and is pushed its own way instead. Everything else that wants to know what a body falls with asks here.
class BodyGravity
{
public:
    explicit BodyGravity(JPH::PhysicsSystem& system);

    // From the next step on. `up` has length one, and is the World's for all but a dynamic body. Wakes nothing.
    void Set(PhysicsBodyId body, float scale, const Vec3d& up);
    void Forget(PhysicsBodyId body);

    [[nodiscard]] float ScaleOf(PhysicsBodyId body) const;
    [[nodiscard]] Vec3d UpOf(PhysicsBodyId body) const;
    // What gravity adds in `seconds`; nothing for a body it does not move.
    [[nodiscard]] JPH::Vec3 VelocityFrom(const JPH::Body& body, float seconds) const;
    [[nodiscard]] JPH::Vec3 AccelerationOf(const JPH::Body& body) const { return VelocityFrom(body, 1.0f); }

    // Once for each step of the backend and right before it, which then has the push in every collision step.
    void PushOwnWay();
    [[nodiscard]] std::size_t OwnWayCount() const { return FallingOwnWay.size(); }

private:
    struct OwnWay
    {
        PhysicsBodyId Body;
        Vec3d Up;
        float Scale;
    };

    [[nodiscard]] const OwnWay* Find(PhysicsBodyId body) const;

    JPH::PhysicsSystem& System;
    std::vector<OwnWay> FallingOwnWay; // by body
};
