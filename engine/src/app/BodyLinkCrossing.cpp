#include <app/BodyLinkCrossing.h>

#include <ecs/World.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <movement/LinkCrossingLog.h>
#include <movement/LinkTraversal.h>
#include <physics/BodiesAtApertures.h>
#include <seat/SeatRelations.h>
#include <world/relocation/Relocation.h>
#include <zone/CrossingAdmission.h>
#include <zone/CrossingPoints.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <optional>
#include <vector>

namespace
{
    LocalCollisionKey KeyOf(const ResolvedLinkEnd& end) { return LocalCollisionKey{ end.Id, end.Side }; }

    // How far the centre that came through stands from where the mapping alone puts it: in front of the
    // exit's plane, and short of a second aperture the rest of the step reaches.
    Vec3d Adjustment(const ResolvedLinks& links, const ResolvedLinkEnd& entered, const ApertureFrame& exit,
                     const Vec3d& crossedAt, const Vec3d& carried, BodyCrossingStats& stats)
    {
        if (const std::optional<LinkEndCrossing> second =
                NextApertureAfterExit(links, entered.Id, entered.Side, crossedAt, carried))
        {
            ++stats.StoppedAtSecondAperture;
            const ApertureFrame& frame = *second->End.Frame;
            return second->Crossing.Point + frame.Normal * ApertureStandOff(frame) - carried;
        }
        return exit.Normal * std::max(0.0f, ApertureStandOff(exit) - ApertureSignedDistance(exit, carried));
    }

    // Everyone goes or no one does. One ahead of the middle goes first, so this is asked before the body is let in.
    CrossingRefusal RefusalOfOccupants(const World& world, EntityId body, const CrossingEnd& end)
    {
        for (const EntityId occupant : OccupantsOn(world, body))
            if (const CrossingRefusal refusal = AdmitCrossing(world, occupant, end).Refusal;
                refusal != CrossingRefusal::None)
                return refusal;
        return CrossingRefusal::None;
    }

    CrossingRefusal Carry(World& world, BodiesAtApertures& bodies, const ResolvedLinks& links, const BodySweep& sweep,
                          const LinkEndCrossing& through, BodyCrossingStats& stats)
    {
        const ResolvedLinkEnd& entered = through.End;
        const CrossingEnd end = CrossingEndOf(entered);
        const CrossingAdmission admitted = AdmitCrossing(world, sweep.Entity, end);
        if (admitted.Refusal != CrossingRefusal::None)
            return admitted.Refusal;
        if (const CrossingRefusal refusal = RefusalOfOccupants(world, sweep.Entity, end);
            refusal != CrossingRefusal::None)
            return refusal;
        // It met the level and not the opening, so there is nothing around it on the far side.
        if (sweep.At != KeyOf(entered))
            return CrossingRefusal::NoLocalCollision;

        const ResolvedLinkEnd exit = EndOf(*entered.Link, OtherSide(entered.Side));
        RigidRelocation relocation{ .Mapping = MappingFrom(*entered.Link, entered.Side),
                                    .TickFraction = through.Crossing.Fraction };
        Transform3f pose = relocation.Mapping;
        pose.Position += Adjustment(links, entered, *exit.Frame, pose.TransformPoint(through.Crossing.Point),
                                    pose.TransformPoint(sweep.To), stats);
        relocation.PoseMapping = pose;
        const KeyedAperture out{ KeyOf(exit), *exit.Frame };
        if (RelocateThroughLink(world, sweep.Entity, relocation, end, admitted).Outcome != RelocationOutcome::Relocated)
            return CrossingRefusal::RelocationRefused;
        bodies.CameOutOf(sweep.Entity, out);
        if (admitted.Transfer)
            EnsureLinkCrossings(world).Transfers.push_back(ZoneTransfer{ sweep.Entity, *admitted.Transfer });
        ++stats.Crossed;
        return CrossingRefusal::None;
    }
}

bool ApertureClosedToBody(const World& world, EntityId body, LocalCollisionKey aperture)
{
    const ResolvedLinks* links = world.TryGetResource<ResolvedLinks>();
    const ResolvedLink* link = links != nullptr ? links->Find(aperture.Link) : nullptr;
    return ApertureClosedTo(world, body, aperture)
        || (link != nullptr
            && RefusalOfOccupants(world, body, CrossingEndOf(EndOf(*link, aperture.Side))) != CrossingRefusal::None);
}

void CrossSweptBodies(World& world, BodiesAtApertures& bodies, BodyCrossingStats& stats)
{
    const ResolvedLinks* links = std::as_const(world).TryGetResource<ResolvedLinks>();
    if (links == nullptr)
        return;
    for (const BodySweep& sweep : bodies.Sweeps())
    {
        // The wall is solid outside the opening, so a centre a hair past its edge went through it.
        const std::optional<LinkEndCrossing> through = FirstApertureCrossing(
            links->Active(), links->Waiting(), sweep.From, sweep.To, ApertureTolerance::CollisionCut,
            [](const ResolvedLinkEnd& end) { return end.Participation.Physics; });
        if (!through || !world.IsAlive(sweep.Entity))
            continue;
        const CrossingRefusal refusal = Carry(world, bodies, *links, sweep, *through, stats);
        if (refusal == CrossingRefusal::None)
            continue;
        ++stats.Held[static_cast<std::size_t>(refusal)];
        bodies.HoldInFront(world, sweep, *through->End.Frame);
    }
}

void PublishCrossingPoints(World& world, const BodiesAtApertures& bodies)
{
    CrossingPoints* points = world.TryGetResource<CrossingPoints>();
    if (points == nullptr && bodies.Sweeps().empty())
        return;
    if (points == nullptr)
        points = &world.AddResource<CrossingPoints>();
    std::vector<CrossingPoint> centres;
    centres.reserve(bodies.Sweeps().size());
    for (const BodySweep& sweep : bodies.Sweeps())
        centres.push_back({ .Root = sweep.Entity, .Local = sweep.LocalCentre });
    points->Replace(centres);
}
