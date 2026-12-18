#include "SightScan.h"

#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagQuery.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <perception/PerceptionFrame.h>
#include <physics/PhysicsQueries.h>
#include <spatial/sight/SightPlacement.h>

#include <algorithm>

SightScan::SightScan(const PhysicsWorld& physics)
    : Physics(physics)
{
}

void SightScan::Gather(const World& world, const StoragePartitionSet& partitions)
{
    if (QueriedWorld != &world)
    {
        Sensors.emplace(world);
        Targets.emplace(world);
        QueriedWorld = &world;
    }

    Placed.clear();
    Sensors->ForEachChunkIn(partitions, [this](auto& view) {
        const auto transforms = view.template Read<WorldTransform>();
        const auto sensors = view.template Read<SightSensor>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            Placed.push_back({ view.Entity(row), PlaceSightObserver(sensors[row], transforms[row].Value),
                               sensors[row].LooksFor });
    });
    std::ranges::sort(Placed, {}, &PlacedObserver::Entity);

    PlacedTargets.clear();
    Targets->ForEachChunkIn(partitions, [this](auto& view) {
        const auto transforms = view.template Read<WorldTransform>();
        const auto targets = view.template Read<SightTarget>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            PlacedTargets.push_back({ view.Entity(row), PlaceSightTarget(targets[row], transforms[row].Value) });
    });
    std::ranges::sort(PlacedTargets, {}, &PlacedTarget::Entity);

    ObserverIds.clear();
    for (const PlacedObserver& observer : Placed)
        ObserverIds.push_back(observer.Entity);
    TaggedThisTick = 0;
}

std::span<const std::uint8_t> SightScan::TargetsCarrying(const World& world, GameplayTagId tag)
{
    for (std::size_t index = 0; index < TaggedThisTick; ++index)
        if (Tagged[index].Tag == tag)
            return Tagged[index].Carrying;
    if (TaggedThisTick == Tagged.size())
        Tagged.emplace_back();
    TaggedTargets& tagged = Tagged[TaggedThisTick++];
    tagged.Tag = tag;
    tagged.Carrying.assign(PlacedTargets.size(), 0);
    const GameplayTagRegistry* registry = world.TryGetResource<GameplayTagRegistry>();
    if (registry == nullptr || !world.IsRegistered<GameplayTagContainer>())
        return tagged.Carrying;
    GameplayTagQuery query;
    query.AddAny(tag, GameplayTagMatchMode::Hierarchical);
    for (std::size_t index = 0; index < PlacedTargets.size(); ++index)
        if (const GameplayTagContainer* tags = world.TryGet<GameplayTagContainer>(PlacedTargets[index].Entity))
            tagged.Carrying[index] = query.Matches(*tags, *registry) ? 1 : 0;
    return tagged.Carrying;
}

void SightScan::Run(const World& world, const StoragePartitionSet& partitions, const SightScanSettings& settings,
                    PerceptionFrame& frame, SightStats& stats, std::vector<SightTraceRow>& trace)
{
    if (!world.IsRegistered<SightSensor>() || !world.IsRegistered<SightTarget>())
    {
        Cursors.clear();
        Held.clear();
        HeldRows.clear();
        return;
    }
    Gather(world, partitions);
    stats.Sensors = static_cast<std::uint32_t>(Placed.size());
    stats.Targets = static_cast<std::uint32_t>(PlacedTargets.size());

    const std::uint32_t interval = std::max(settings.ScanIntervalTicks, 1u);
    const PhysicsQueries physics(Physics);
    for (const PlacedObserver& observer : Placed)
    {
        if (!observer.Eye)
        {
            ++stats.UnusableSensors;
            continue;
        }
        const SightObserver& eye = *observer.Eye;
        const bool traced = settings.Trace
            && (!settings.TracedObserver.IsValid() || settings.TracedObserver == observer.Entity);
        const HeldScan* held = interval > 1 ? FindHeld(observer.Entity) : nullptr;
        if (held != nullptr && !traced && (observer.Entity.Index + settings.Tick) % interval != 0)
        {
            Replay(world, *held, settings.Sense, frame);
            ++stats.HeldScans;
            continue;
        }
        const EntityId ignore[] = { observer.Entity };
        const PhysicsQueryFilter filter{ .IgnoreEntities = ignore, .Collision = kSightQuery };

        const bool filtered = observer.LooksFor.IsValid();
        const std::span<const std::uint8_t> carrying =
            filtered ? TargetsCarrying(world, observer.LooksFor) : std::span<const std::uint8_t>{};
        const auto lookedFor = [&](std::uint32_t index) {
            return PlacedTargets[index].Entity != observer.Entity && (!filtered || carrying[index] != 0);
        };

        Geometry.clear();
        InView.clear();
        for (std::uint32_t index = 0; index < PlacedTargets.size(); ++index)
        {
            Geometry.push_back(lookedFor(index) ? TestSightGeometry(eye, PlacedTargets[index].Sample)
                                                : SightOutcome::OutOfRange);
            if (lookedFor(index) && Geometry.back() == SightOutcome::Seen)
                InView.push_back(index);
        }
        GrantRays(observer.Entity, settings.RaysPerObserver);

        frame.BeginScan(observer.Entity, settings.Sense);
        ScanCoverage coverage = ScanCoverage::Complete;
        for (std::uint32_t index = 0; index < PlacedTargets.size(); ++index)
        {
            if (!lookedFor(index))
                continue;
            const PlacedTarget& target = PlacedTargets[index];
            ++stats.Candidates;

            SightResult result{ .Outcome = Geometry[index] };
            if (result.Outcome == SightOutcome::Seen)
            {
                if (Granted[index] != 0)
                {
                    result = TestSight(physics, eye, target.Sample, target.Entity, filter);
                    stats.Raycasts += result.CastRay ? 1u : 0u;
                }
                else
                {
                    result.Outcome = SightOutcome::Untested;
                    coverage = ScanCoverage::Partial;
                }
            }

            switch (result.Outcome)
            {
            case SightOutcome::Seen:
                ++stats.Seen;
                frame.Add(target.Entity, target.Sample, 1.0f);
                break;
            case SightOutcome::OutOfRange: ++stats.OutOfRange; break;
            case SightOutcome::OutsideCone: ++stats.OutsideCone; break;
            case SightOutcome::Blocked: ++stats.Blocked; break;
            case SightOutcome::Untested: ++stats.Untested; break;
            }
            if (traced)
                trace.push_back({ .Observer = observer.Entity,
                                  .Target = target.Entity,
                                  .Eye = eye.Eye,
                                  .Sample = target.Sample,
                                  .Outcome = result.Outcome,
                                  .HitPoint = result.HitPoint });
        }
        frame.EndScan(coverage);
        stats.PartialScans += coverage == ScanCoverage::Partial ? 1u : 0u;
        if (interval > 1)
            Hold(observer.Entity, frame, coverage);
    }
    std::swap(Cursors, NextCursors);
    NextCursors.clear();
    std::swap(Held, NextHeld);
    std::swap(HeldRows, NextHeldRows);
    NextHeld.clear();
    NextHeldRows.clear();
}

const SightScan::HeldScan* SightScan::FindHeld(EntityId observer) const
{
    const auto found = std::ranges::lower_bound(Held, observer, {}, &HeldScan::Observer);
    return found != Held.end() && found->Observer == observer ? &*found : nullptr;
}

void SightScan::Hold(EntityId observer, const PerceptionFrame& frame, ScanCoverage coverage)
{
    const std::span<const Observation> rows = frame.LastScanRows();
    NextHeld.push_back({ observer, static_cast<std::uint32_t>(NextHeldRows.size()),
                         static_cast<std::uint32_t>(rows.size()), coverage });
    NextHeldRows.insert(NextHeldRows.end(), rows.begin(), rows.end());
}

void SightScan::Replay(const World& world, const HeldScan& held, GameplayTagId sense, PerceptionFrame& frame)
{
    frame.BeginScan(held.Observer, sense);
    for (const Observation& row : std::span<const Observation>(HeldRows).subspan(held.First, held.Count))
        if (world.IsAlive(row.Subject))
            frame.AddHeld(row);
    frame.EndScan(held.Coverage);
    Hold(held.Observer, frame, held.Coverage);
    const auto cursor = std::ranges::lower_bound(Cursors, held.Observer, {}, &RayCursor::Observer);
    if (cursor != Cursors.end() && cursor->Observer == held.Observer)
        NextCursors.push_back(*cursor);
}

void SightScan::GrantRays(EntityId observer, std::uint32_t raysPerObserver)
{
    Granted.assign(PlacedTargets.size(), 0);
    if (InView.size() <= raysPerObserver)
    {
        for (const std::uint32_t index : InView)
            Granted[index] = 1;
        return;
    }

    // Rays go round the in-view targets in id order, starting after the last
    // one this observer tested, so each is tested within ceil(in view / rays)
    // ticks while the set holds still.
    const auto cursor = std::ranges::lower_bound(Cursors, observer, {}, &RayCursor::Observer);
    std::size_t first = 0;
    if (cursor != Cursors.end() && cursor->Observer == observer)
    {
        const auto after = std::ranges::upper_bound(InView, cursor->LastTested, {},
                                                    [this](std::uint32_t index) { return PlacedTargets[index].Entity; });
        first = after == InView.end() ? 0 : static_cast<std::size_t>(after - InView.begin());
    }
    std::uint32_t last = 0;
    for (std::uint32_t granted = 0; granted < raysPerObserver; ++granted)
    {
        last = InView[(first + granted) % InView.size()];
        Granted[last] = 1;
    }
    NextCursors.push_back({ observer, PlacedTargets[last].Entity });
}
