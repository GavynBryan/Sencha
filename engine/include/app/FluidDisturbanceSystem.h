#pragma once

#include <ecs/CachedQuery.h>
#include <math/geometry/3d/Plane.h>
#include <physics/FluidDisturbance.h>
#include <physics/FluidQuery.h>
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

// Rings the surface of a fluid, and presents its splash cue, wherever a character, a body or a projectile
// goes through it or moves about in it. Only a machine that presents runs it, once a tick, after any
// ticks a correction replayed. It judges by where each thing is drawn, so it sees what other machines
// simulate too. docs/physics/fluid-volumes.md, "What it shows of what moves in it".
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
    struct MovingThing
    {
        EntityId Entity;
        FluidMover Motion;
    };

    void FindLevels(World& world, const StoragePartitionSet& partitions);
    void FindMoving(World& world, const StoragePartitionSet& partitions);
    template <typename Moves, typename MoverOf>
    void FindMovingIn(Moves& query, World& world, const StoragePartitionSet& partitions, MoverOf&& moverOf);
    void Disturb(World& world, const MovingThing& moving, std::uint64_t tick, double tickSeconds);

    void Splash(const World& world, const MovingThing& moving, const FluidSample& fluid, const FluidDisturbance& made,
                std::uint64_t tick);
    [[nodiscard]] float MassOf(const World& world, EntityId body, float authored, float reach) const;

    const PhysicsWorld* Physics;
    VerbDispatcher* Verbs;
    CachedQuery<Query<Read<FluidVolume>>> Volumes;
    CachedQuery<Query<Read<WorldTransformHistory>, Read<WorldTransform>, Read<CharacterController>>> Characters;
    CachedQuery<Query<Read<WorldTransformHistory>, Read<WorldTransform>, Read<RigidBody>, Read<Collider>>> Bodies;
    CachedQuery<Query<Read<WorldTransformHistory>, Read<WorldTransform>, Read<ProjectileFlight>, Read<Projectile>>> Projectiles;
    // The height of every fluid's surface, each once.
    std::vector<Plane> Levels;
    std::vector<MovingThing> Moving;
};
