#include <physics/PhysicsStepSystem.h>

#include <app/GameContexts.h>
#include <world/RuntimeWorld.h>
#include <world/WorldGravity.h>
#include <world/transform/TransformPropagation.h>

PhysicsStepSystem::PhysicsStepSystem()
    : FluidSolids(Shapes)
    , Bodies(Simulation)
    , Vehicles(Simulation)
    , Joints(Simulation)
    , Buoyancy(Simulation)
    , CollisionSets(Simulation, Shapes)
    , AtApertures(Simulation, CollisionSets)
    , Characters(Simulation, &CollisionSets)
{
    Simulation.SetShapeCache(&Shapes);
}

PhysicsStepSystem::~PhysicsStepSystem() = default;

void PhysicsStepSystem::ZoneResidency(ZoneResidencyContext& ctx)
{
    for (const ZoneResidencyChange& change : ctx.Changes)
    {
        const bool detaching =
            change.Kind == ZoneResidencyChangeKind::Detaching;
        const bool leftPhysics =
            change.Previous.Physics && !change.Current.Physics;
        if (!detaching && !leftPhysics)
            continue;

        // Final visit happens while the partition and its entities are still
        // alive. Capture dynamic state and strip backend links before RuntimeWorld
        // destroys the partition.
        Characters.EvictPartition(ctx.Entities, change.Partition);
        Bodies.EvictPartition(ctx.Entities, change.Partition);
    }
}

void PhysicsStepSystem::Physics(PhysicsContext& ctx)
{
    const float dt = static_cast<float>(ctx.Time.DeltaSeconds);

    if (ctx.Entities.IsRegistered<WorldTransform>())
        PropagateTransforms(ctx.Entities, ctx.Partitions, TransformPropagationDomain::Simulation,
                            ctx.Config.Runtime.TransformForceFullPropagation);
    // Before the sync, which makes bodies a level authored asleep: a change wakes only those already here.
    Simulation.SetGravity(WorldGravityOf(ctx.Entities).Acceleration());
    FluidSolids.Sync(ctx.Entities, ctx.Partitions);
    Bodies.SyncToPhysics(ctx.Entities, ctx.Partitions, dt);
    Vehicles.SyncToPhysics(ctx.Entities, ctx.Partitions);
    Joints.SyncToPhysics(ctx.Entities, ctx.Partitions, Bodies.BodySetVersion());
    Buoyancy.Apply(ctx.Entities, ctx.Partitions, dt);
    ReportBeyondReach();
    (void)CollisionSets.BuildPending();
    AtApertures.BeforeStep(ctx.Entities, dt);
    Simulation.Step(dt, CollisionSteps);
    ReportCapacityFailures();
    Bodies.SyncFromPhysics(ctx.Entities, ctx.Partitions);
    Vehicles.SyncFromPhysics(ctx.Entities, ctx.Partitions);
    Joints.SyncFromPhysics(ctx.Entities);
    AtApertures.AfterStep();
}

void PhysicsStepSystem::SyncBodiesBetweenTicks(World& world)
{
    const StoragePartitionSet partitions = Bodies.HeldPartitions();
    if (world.IsRegistered<WorldTransform>())
        PropagateTransforms(world, partitions, TransformPropagationDomain::Simulation);
    FluidSolids.Sync(world, partitions);
    Bodies.SyncBodies(world, partitions);
}

void PhysicsStepSystem::ReportCapacityFailures()
{
    const PhysicsCapacityFailures& now = Simulation.GetCapacityFailures();
    const bool failed = now.BodiesRefused != ReportedFailures.BodiesRefused
        || now.OverflowedSteps != ReportedFailures.OverflowedSteps;
    ReportedFailures = now;
    if (failed && CapacityLog.Record() && Log != nullptr)
    {
        Log->Error("Physics capacity exceeded: {} bodies refused and {} steps dropped contacts so far",
                   now.BodiesRefused, now.OverflowedSteps);
    }
    if (const auto ended = CapacityLog.EndPeriod(); ended.has_value() && Log != nullptr)
        Log->Warn("Physics is within capacity again after {} ticks over it", ended->Periods);
}

// Counted by the movers' choices since the last tick.
void PhysicsStepSystem::ReportBeyondReach()
{
    const std::uint64_t now = CollisionSets.Stats().BeyondReach;
    const bool failed = now != ReportedBeyondReach;
    ReportedBeyondReach = now;
    if (failed && ReachLog.Record() && Log != nullptr)
        Log->Warn("Something larger than a local collision set's reach ({:.1f} m past the aperture unless more was "
                  "asked) is at an aperture; it meets the level's static geometry there, so the aperture is solid to "
                  "it until a set that reaches far enough is built",
                  LocalCollisionSets::ReachMargin);
    if (const auto ended = ReachLog.EndPeriod(); ended.has_value() && Log != nullptr)
        Log->Warn("Nothing is beyond a local collision set's reach any more, after {} ticks", ended->Periods);
}
