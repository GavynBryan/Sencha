#pragma once

#include <core/hash/Fnv1a.h>
#include <physics/PhysicsWorld.h>

#include <cstdint>
#include <span>

// Every body's pose and velocities by their exact bits. The expected hashes are committed,
// so what is hashed and in which order is fixed.
inline void HashBodies(std::uint64_t& hash, const PhysicsWorld& world, std::span<const PhysicsBodyId> bodies)
{
    for (const PhysicsBodyId body : bodies)
    {
        const BodyTransform pose = world.GetBodyTransform(body);
        const Vec3d linear = world.GetLinearVelocity(body);
        const Vec3d angular = world.GetAngularVelocity(body);
        for (const float value : { pose.Position.X, pose.Position.Y, pose.Position.Z, pose.Rotation.X,
                                   pose.Rotation.Y, pose.Rotation.Z, pose.Rotation.W, linear.X, linear.Y,
                                   linear.Z, angular.X, angular.Y, angular.Z })
            HashFnv1aValue(hash, value);
    }
}
