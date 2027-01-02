#include <physics/FluidBuoyancy.h>

#include <ecs/World.h>
#include <physics/FluidQuery.h>
#include <physics/PhysicsWorld.h>
#include <physics/SensorOverlaps.h>
#include <physics/components/RigidBody.h>

#include <algorithm>
#include <optional>
#include <utility>

void FluidBuoyancy::Apply(World& world, const StoragePartitionSet& partitions, float dt)
{
    if (!world.IsRegistered<FluidVolume>() || !world.IsRegistered<RigidBody>() || !world.IsRegistered<PhysicsBodyLink>())
        return;
    FindFluids(world, partitions);
    WakeWhereFluidChanged();
    FindBodies(world);
    for (const BodyInFluid& body : Bodies)
        Simulation->ApplyBuoyancy(body.Body, body.Acting->Medium, body.Buoyancy, dt);
}

void FluidBuoyancy::FindFluids(World& world, const StoragePartitionSet& partitions)
{
    std::swap(Fluids, LastFluids);
    Fluids.clear();
    const World& reader = world;
    Volumes.In(world).ForEachChunkIn(partitions, [&](auto& view) {
        const auto volumes = view.template Read<FluidVolume>();
        const auto links = view.template Read<PhysicsBodyLink>();
        for (std::uint32_t index = 0; index < view.Count(); ++index)
        {
            const EntityId volume = view.Entity(index);
            const std::optional<Plane> surface = FluidSurfaceOf(reader, volume);
            if (!surface)
                continue;
            const FluidVolume& authored = volumes[index];
            Fluids.push_back({ .Volume = volume,
                               .Medium = { .Surface = *surface,
                                           .Flow = FluidFlowOf(reader, volume),
                                           .DensityScale = authored.DensityScale,
                                           .LinearDrag = authored.LinearDrag,
                                           .AngularDrag = authored.AngularDrag },
                               .Bounds = Simulation->GetWorldBounds(links[index].Body) });
        }
    });
    std::ranges::sort(Fluids, {}, &Fluid::Volume);
}

// A body asleep in fluid gets nothing from it, so one that floats would stay where it was when
// the fluid rises or drains. A volume seen for the first time leaves what was authored asleep in it.
void FluidBuoyancy::WakeWhereFluidChanged()
{
    for (const Fluid& last : LastFluids)
    {
        const auto now = std::ranges::lower_bound(Fluids, last.Volume, {}, &Fluid::Volume);
        const bool here = now != Fluids.end() && now->Volume == last.Volume;
        if (here && *now == last)
            continue;
        Simulation->WakeBodiesNear(last.Bounds);
        if (here)
            Simulation->WakeBodiesNear(now->Bounds);
    }
}

// The sensors say which entity is in, and one of a group may be beside the volume and below its surface.
void FluidBuoyancy::AddThoseIn(const World& world, const Fluid& fluid, EntityId entity)
{
    const PhysicsBodyLink* link = world.TryGet<PhysicsBodyLink>(entity);
    const PhysicsBodyLink* sensor = world.TryGet<PhysicsBodyLink>(fluid.Volume);
    if (link == nullptr || sensor == nullptr)
        return;
    const BodyGroup group = Simulation->GroupOfBody(link->Body);
    const RigidBody* authored = world.TryGet<RigidBody>(entity);
    const float buoyancy = authored != nullptr ? authored->Buoyancy : group.Buoyancy;
    for (const PhysicsBodyId body : group.Bodies())
        if (group.Others.empty() || Simulation->AreWithin(body, sensor->Body, 0.0f))
            Bodies.push_back({ .Body = body, .Buoyancy = buoyancy, .Acting = &fluid });
}

void FluidBuoyancy::FindBodies(const World& world)
{
    Bodies.clear();
    const SensorOverlaps* overlaps = world.TryGetResource<SensorOverlaps>();
    if (overlaps == nullptr)
        return;
    for (const Fluid& fluid : Fluids)
        for (const SensorPair& pair : std::ranges::equal_range(overlaps->Pairs(), fluid.Volume, {}, &SensorPair::Sensor))
            AddThoseIn(world, fluid, pair.Activator);

    // One volume acts on a body in several, as one answers QueryFluidAt: each in turn would lift it again.
    std::ranges::sort(Bodies, [](const BodyInFluid& a, const BodyInFluid& b) {
        if (a.Body != b.Body)
            return a.Body.Value < b.Body.Value;
        return FluidPrecedes(a.Acting->Volume, a.Acting->Medium.Surface, b.Acting->Volume, b.Acting->Medium.Surface);
    });
    const auto repeated = std::ranges::unique(Bodies, {}, &BodyInFluid::Body);
    Bodies.erase(repeated.begin(), repeated.end());
}
