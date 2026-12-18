#include <movement/LinkCrossingLog.h>

#include <ecs/World.h>

void RecordLinkCrossing(LinkCrossings& log, LinkCrossingEvent event)
{
    event.Origin = log.Recording;
    log.Events.push_back(event);
    LinkTraversalStats& stats = log.Stats;
    if (event.Origin == LinkCrossingOrigin::Replayed)
    {
        ++stats.ReplayedEvents;
        return;
    }
    switch (event.Kind)
    {
    case LinkCrossingEventKind::OverlapBegan: ++stats.OverlapStarts; break;
    case LinkCrossingEventKind::Committed: ++stats.Commits; break;
    case LinkCrossingEventKind::BackedOut: ++stats.BackOuts; break;
    case LinkCrossingEventKind::Cleared: ++stats.Cleared; break;
    case LinkCrossingEventKind::Abandoned: ++stats.Abandoned; break;
    case LinkCrossingEventKind::Held: ++stats.Refusals[static_cast<std::size_t>(event.Refusal)]; break;
    case LinkCrossingEventKind::CentreBehind: ++stats.CentresBehind; break;
    case LinkCrossingEventKind::Reconciled: break;
    }
}

LinkCrossings& EnsureLinkCrossings(World& world)
{
    return world.HasResource<LinkCrossings>() ? world.GetResource<LinkCrossings>()
                                              : world.AddResource<LinkCrossings>();
}

LinkCrossingReplay::LinkCrossingReplay(World& world)
    : Log(&EnsureLinkCrossings(world))
    , Outer(Log->Recording)
{
    Log->Recording = LinkCrossingOrigin::Replayed;
}

LinkCrossingReplay::~LinkCrossingReplay()
{
    Log->Recording = Outer;
}
