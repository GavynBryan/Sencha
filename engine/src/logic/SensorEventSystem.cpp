#include <logic/SensorEventSystem.h>

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <authored/AuthoredEventDispatcher.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <logic/ResponsesSystem.h>
#include <logic/SensorEvents.h>
#include <physics/SensorOverlaps.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>

// Ahead of the responses, so what a sample saw is answered at the pass that reads it.
void SensorEventSystem::Order(SystemOrder& order)
{
    order.BeforeIfPresent<ResponsesSystem>();
}

void SensorEventSystem::ReportLosses(const SensorOverlaps& overlaps)
{
    if (overlaps.OverflowCount() != ReportedOverflows)
    {
        ReportedOverflows = overlaps.OverflowCount();
        Log.Warn("sensor events: a sample overflowed and was dropped; crossings in it are lost");
    }
    if (overlaps.RefusedSeedCount() != ReportedRefusedSeeds)
    {
        Log.Warn("sensor events: {} occupied sensor pairs were past the capacity to remember; their next enter or "
                 "exit is wrong",
                 overlaps.RefusedSeedCount() - ReportedRefusedSeeds);
        ReportedRefusedSeeds = overlaps.RefusedSeedCount();
    }
}

void SensorEventSystem::AnnounceSample(const SensorOverlaps& overlaps)
{
    const std::span<const SensorOccurrence> occurrences = overlaps.Occurrences();
    if (occurrences.empty() || occurrences.front().Tick < NextSampleTick)
        return;
    NextSampleTick = occurrences.front().Tick + 1;

    for (const SensorOccurrence& occurrence : occurrences)
    {
        const auto [sensor, activator] = occurrence.Pair;
        const AuthoredAnnounceOptions sampled{ .HappenedAt = occurrence.Tick };
        // Staying begins with entering: an entry sample is the first sample inside.
        if (occurrence.Transition == SensorTransition::Enter)
            (void)Events.Announce(sensor, SensorEntered{ activator }, sampled);
        if (occurrence.Transition != SensorTransition::Exit)
            (void)Events.Announce(sensor, SensorStayed{ activator }, sampled);
        else
            (void)Events.Announce(sensor, SensorExited{ activator }, sampled);
    }
}

void SensorEventSystem::AnnounceInteractions(SensorInteractions& requests, const SensorOverlaps* overlaps,
                                             std::uint64_t now)
{
    std::size_t kept = 0;
    for (const SensorInteractions::Request& request : requests.Requests)
    {
        if (request.Tick >= now)
        {
            requests.Requests[kept++] = request;
            continue;
        }
        if (overlaps == nullptr)
            continue;
        for (const SensorPair& pair : overlaps->Pairs())
            if (pair.Activator == request.Activator)
                (void)Events.Announce(pair.Sensor, SensorInteracted{ request.Activator },
                                      { .HappenedAt = request.Tick });
    }
    requests.Requests.resize(kept);
}

void SensorEventSystem::FixedLogic(FixedLogicContext& ctx)
{
    World& world = ctx.Entities;
    const SensorOverlaps* overlaps = world.TryGetResource<SensorOverlaps>();
    if (overlaps != nullptr)
    {
        ReportLosses(*overlaps);
        AnnounceSample(*overlaps);
    }
    SensorInteractions& requests = world.GetResource<SensorInteractions>();
    if (!IsSimulationAuthority(world))
        requests.Requests.clear();
    AnnounceInteractions(requests, overlaps, ctx.Time.TickIndex);
}

void SensorEventSystem::ZoneResidency(ZoneResidencyContext& ctx)
{
    World& world = ctx.Entities;
    for (const ZoneResidencyChange& change : ctx.Changes)
    {
        const bool stopped = change.Previous.Logic && !change.Current.Logic;
        if (change.Kind != ZoneResidencyChangeKind::Detaching && !stopped)
            continue;
        std::erase_if(world.GetResource<SensorInteractions>().Requests,
                      [&](const SensorInteractions::Request& request) {
                          return world.IsAlive(request.Activator)
                              && world.GetEntityPartition(request.Activator) == change.Partition;
                      });
    }
}

SensorEventSystem& RegisterSensorEventSystem(EngineSchedule& schedule, World& world, AuthoredEventDispatcher& events,
                                             LoggingProvider& logging)
{
    if (world.TryGetResource<SensorInteractions>() == nullptr)
        world.AddResource<SensorInteractions>();
    return schedule.Register<SensorEventSystem>(events, logging.GetLogger<SensorEventSystem>());
}
