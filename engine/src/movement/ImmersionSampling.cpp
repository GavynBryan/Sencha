#include <movement/ImmersionSampling.h>

#include <app/GameContexts.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <movement/components/CharacterFacts.h>
#include <physics/CharacterMoverPool.h>
#include <physics/FluidQuery.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/components/CharacterController.h>
#include <world/SimulationTimeline.h>
#include <world/WorldGravity.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace
{
    // How deep a character stands in fluid where it is now.
    Immersion ImmersionOf(const World& world, const PhysicsQueries& queries, EntityId entity)
    {
        const CharacterController* shape = world.TryGetIfRegistered<CharacterController>(entity);
        const LocalTransform* pose = world.TryGetIfRegistered<LocalTransform>(entity);
        if (shape == nullptr || pose == nullptr)
            return {};
        const float halfHeight = CapsuleHalfSegment(*shape) + shape->Radius;
        const Vec3d middle = pose->Value.Position;
        const Vec3d feet = middle - GravityOf(world).Up * halfHeight;

        // The feet find shallow fluid. The middle keeps it when they press into the floor a volume ends at.
        Immersion deepest;
        for (const Vec3d& point : { feet, middle })
            if (const std::optional<FluidSample> fluid = QueryFluidAt(world, queries, point))
            {
                const float overFeet = -fluid->Surface.SignedDistanceTo(feet);
                const float fraction = std::clamp(overFeet / (2.0f * halfHeight), 0.0f, 1.0f);
                if (!deepest.Volume.IsValid() || fraction > deepest.Fraction)
                    deepest = Immersion{ .Volume = fluid->Volume, .Fraction = fraction };
            }
        return deepest;
    }
}

void SampleImmersion(World& world, const CharacterMoverPool* movers, EntityId entity)
{
    const Immersion* held = std::as_const(world).TryGetIfRegistered<Immersion>(entity);
    if (held == nullptr)
        return;
    const Immersion now =
        movers != nullptr ? ImmersionOf(world, PhysicsQueries(movers->Physics()), entity) : Immersion{};
    if (*held != now)
        *world.TryGet<Immersion>(entity) = now;
}

void ImmersionSystem::FixedLogic(FixedLogicContext& ctx)
{
    World& world = ctx.Entities;
    if (!world.IsRegistered<Immersion>())
        return;
    const CharacterMoverPool* movers = Physics != nullptr ? &Physics->GetCharacterMovers() : nullptr;
    Carriers.clear();
    std::as_const(world).ForEachComponent<Immersion>([&](EntityId entity, const Immersion&) {
        if (ctx.Partitions.Contains(world.GetEntityPartition(entity)) && IsSimulatedHere(world, entity))
            Carriers.push_back(entity);
    });
    for (const EntityId entity : Carriers)
        SampleImmersion(world, movers, entity);
}
