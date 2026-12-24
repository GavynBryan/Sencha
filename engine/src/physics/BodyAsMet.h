#pragma once

// Internal Jolt-side header: a body a character meets where it is, or as the image on the far side of a link
// (LinkImages.h). Places, directions and velocities are on the side it is met; what is done to it reaches the body.

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/Body.h>

#include <math/geometry/3d/Transform3d.h>
#include <physics/PhysicsTypes.h>

struct PhysicsWorldImpl;

class BodyAsMet
{
public:
    // Either a body or an image of one. It has to be in the world.
    BodyAsMet(PhysicsWorldImpl& world, JPH::BodyID met);

    [[nodiscard]] const JPH::Body& Real() const { return Body; }

    [[nodiscard]] JPH::Vec3 LinearVelocity() const;
    [[nodiscard]] JPH::Vec3 AngularVelocity() const;
    [[nodiscard]] JPH::Vec3 VelocityAt(JPH::RVec3Arg point) const;
    // What gravity adds in `seconds`; nothing for a body it does not move.
    [[nodiscard]] JPH::Vec3 VelocityFromGravity(float seconds) const;
    // Of the body for a push at `point` along `direction`, spin included; zero for one the solver does not move.
    [[nodiscard]] float InverseMassAt(JPH::RVec3Arg point, JPH::Vec3Arg direction) const;

    void ApplyImpulse(JPH::Vec3Arg impulse, JPH::RVec3Arg point);
    void MoveBy(JPH::Vec3Arg offset);

private:
    [[nodiscard]] JPH::RVec3 ToRealPoint(JPH::RVec3Arg point) const;
    [[nodiscard]] JPH::Vec3 ToRealDirection(JPH::Vec3Arg direction) const;
    [[nodiscard]] JPH::Vec3 FromRealDirection(JPH::Vec3Arg direction) const;

    PhysicsWorldImpl& World;
    Transform3f ToReal;
    const JPH::Body& Body;
};
