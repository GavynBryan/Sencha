#pragma once

#include <ecs/CachedQuery.h>
#include <math/geometry/3d/Plane.h>
#include <physics/FluidDisturbance.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/FluidVolume.h>
#include <physics/components/RigidBody.h>
#include <projectile/Projectile.h>
#include <projectile/ProjectileState.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <cstdint>
#include <vector>

class PhysicsWorld;
class StoragePartitionSet;
class VerbDispatcher;
struct PostFixedContext;

// Rings the surface of fluid, and presents its splash cue, wherever a character, a body or a projectile goes through it or moves
// about in it. It judges by where each is drawn, so it sees what other machines simulate too, and
// a replayed tick rings nothing twice. docs/physics/fluid-volumes.md, "What it shows of what moves in it".
class FluidDisturbanceSystem
{
public:
    FluidDisturbanceSystem(const PhysicsWorld& physics, VerbDispatcher& verbs)
        : Physics(&physics)
        , Verbs(&verbs)
    {
    }

    // Once a tick has moved everything, and before its poses are captured.
    void PostFixed(PostFixedContext& ctx);

private:
    struct Surface
    {
        EntityId Volume;
        Plane Level;
    };
    struct MovingThing
    {
        EntityId Entity;
        FluidMover Motion;
    };

    void FindSurfaces(World& world, const StoragePartitionSet& partitions);
    void FindMoving(World& world, const StoragePartitionSet& partitions);
    template <typename Moves, typename MoverOf>
    void FindMovingIn(Moves& query, World& world, const StoragePartitionSet& partitions, MoverOf&& moverOf);
    void Disturb(World& world, const MovingThing& moving, std::uint64_t tick, double tickSeconds);

    void Splash(const World& world, const MovingThing& moving, const Surface& surface, const FluidDisturbance& made,
                std::uint64_t tick);

    const PhysicsWorld* Physics;
    VerbDispatcher* Verbs;
    CachedQuery<Query<Read<FluidVolume>>> Volumes;
    CachedQuery<Query<Read<WorldTransformHistory>, Read<WorldTransform>, Read<CharacterController>>> Characters;
    CachedQuery<Query<Read<WorldTransformHistory>, Read<WorldTransform>, Read<RigidBody>, Read<Collider>>> Bodies;
    CachedQuery<Query<Read<WorldTransformHistory>, Read<WorldTransform>, Read<ProjectileFlight>, Read<Projectile>>> Projectiles;
    std::vector<Surface> Surfaces;
    std::vector<MovingThing> Moving;
};
