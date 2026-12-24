#include "PlacementSession.h"

#include "PlacementRules.h"
#include "PlacementCommand.h"

#include <utility>

const PendingPlacement* PlacementSession::Pending() const
{
    return Current == PlacementPhase::Idle ? nullptr : &Placement;
}

void PlacementSession::Aim(const PlacementSubject& subject, const PlacementSite& site, float yaw,
                           EditorDocument& document, EntityId landedOn)
{
    if (Current == PlacementPhase::Turning)
        return;
    if (Current == PlacementPhase::Idle || Placement.Chain || subject != Placement.Subject
        || landedOn != Placement.LandedOn)
        Placement.Refusal = PlacementRefusal(subject, landedOn, document);
    Placement.Chain.reset();
    Placement.Subject = subject;
    Placement.Site = site;
    Placement.LandedOn = landedOn;
    Pose(yaw);
    Current = PlacementPhase::Aiming;
}

void PlacementSession::Aim(PendingPlacement judged)
{
    if (Current == PlacementPhase::Turning)
        return;
    Placement = std::move(judged);
    Current = PlacementPhase::Aiming;
}

void PlacementSession::Withdraw()
{
    if (Current == PlacementPhase::Aiming)
        Current = PlacementPhase::Idle;
}

bool PlacementSession::BeginTurn()
{
    if (Current != PlacementPhase::Aiming)
        return false;
    TurnStartYaw = Placement.Yaw;
    Toward.reset();
    Current = PlacementPhase::Turning;
    return true;
}

void PlacementSession::Turn(float yaw, std::optional<Vec3d> toward)
{
    if (Current != PlacementPhase::Turning)
        return;
    Pose(yaw);
    Toward = toward;
}

void PlacementSession::CancelTurn()
{
    if (Current != PlacementPhase::Turning)
        return;
    Pose(TurnStartYaw);
    Toward.reset();
    Current = PlacementPhase::Aiming;
}

std::optional<PendingPlacement> PlacementSession::Commit()
{
    if (Current == PlacementPhase::Idle)
        return std::nullopt;
    Current = PlacementPhase::Idle;
    Toward.reset();
    return Placement;
}

void PlacementSession::Clear()
{
    Current = PlacementPhase::Idle;
    Toward.reset();
}

void PlacementSession::Pose(float yaw)
{
    Placement.Yaw = NormalizedYaw(yaw);
    const PlacementPose pose = PlacementRulesOf(Placement.Subject.Key).Pose;
    Placement.Placement = PlacementTransform(Placement.Site, Placement.Yaw, pose);
}
