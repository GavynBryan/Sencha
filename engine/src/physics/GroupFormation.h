#pragma once

#include <math/Quat.h>
#include <math/Vec.h>
#include <physics/PhysicsTypes.h>

#include <vector>

class PhysicsWorld;

// Where the others of a group are and how they move as seen from their leader, taken before the leader is put
// elsewhere. None for a body that leads nothing.
class GroupFormation
{
public:
    GroupFormation(const PhysicsWorld& world, PhysicsBodyId leader);

    // Puts the others where they were from the leader, as that stands and moves now.
    void GoTo(PhysicsWorld& world) const;

private:
    struct Other
    {
        PhysicsBodyId Body;
        BodyTransform Pose;
        Vec3d LinearVelocity;
        Vec3d AngularVelocity;
    };

    PhysicsBodyId Leader;
    std::vector<Other> Others;
};
