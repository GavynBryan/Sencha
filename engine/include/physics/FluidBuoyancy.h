#pragma once

#include <ecs/CachedQuery.h>
#include <math/geometry/3d/Aabb3d.h>
#include <physics/PhysicsTypes.h>
#include <physics/components/FluidVolume.h>
#include <physics/components/PhysicsBodyLink.h>

#include <vector>

class PhysicsWorld;
class StoragePartitionSet;
class World;

// Lifts, slows and carries the dynamic bodies that are in fluid (docs/physics/fluid-volumes.md,
// "What it does to a body").
class FluidBuoyancy
{
public:
    explicit FluidBuoyancy(PhysicsWorld& world) : Simulation(&world) {}

    // After the bodies' own sync and before the step. Who is in which volume is
    // what the sensors found after the step before.
    void Apply(World& world, const StoragePartitionSet& partitions, float dt);

private:
    struct Fluid
    {
        EntityId Volume;
        FluidMedium Medium;
        // Of its sensor, in the world.
        Aabb3d Bounds;

        friend bool operator==(const Fluid&, const Fluid&) = default;
    };
    struct BodyInFluid
    {
        PhysicsBodyId Body;
        float Buoyancy = 0.0f;
        // The one of `Fluids` that acts on it, until they are next found.
        const Fluid* Acting = nullptr;
    };

    void FindFluids(World& world, const StoragePartitionSet& partitions);
    void WakeWhereFluidChanged();
    void FindBodies(const World& world);
    void AddThoseIn(const World& world, const Fluid& fluid, EntityId entity);

    PhysicsWorld* Simulation;
    CachedQuery<Query<Read<FluidVolume>, Read<PhysicsBodyLink>>> Volumes;
    // Both sorted by entity: the fluids of this tick and of the one before.
    std::vector<Fluid> Fluids;
    std::vector<Fluid> LastFluids;
    // Each body in fluid, once.
    std::vector<BodyInFluid> Bodies;
};
