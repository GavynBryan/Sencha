#include "LinkArrival.h"

#include "document/LinkAuthoring.h"

#include <controller/LookOrientation.h>
#include <math/geometry/3d/AimAngles.h>
#include <math/geometry/3d/Plane.h>
#include <math/geometry/3d/ShortestTurnFromUp.h>
#include <physics/components/CharacterController.h>
#include <world/GravityFrame.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/WorldPartitionManifest.h>

#include <cmath>

namespace
{
// Which way is down for somebody, and the heading they walk along in their own axes.
struct Stance
{
    GravityFrame Gravity;
    float Yaw = 0.0f;
};

bool LiesInACeiling(const ApertureFrame& opening, const Vec3d& up)
{
    return opening.Normal.Dot(up) <= -ApertureTolerance::FacesUp;
}

// Into an opening in a wall they walk straight. One in their floor or ceiling has no level way in, so they walk
// whichever way brings them out of a wall facing away from it.
float YawWalkingInto(const ApertureFrame& entry, const GravityFrame& gravity)
{
    const Vec3d up = UpOf(gravity);
    Vec3d heading = -entry.Normal;
    if (ApertureFacesUp(entry, up))
        heading = entry.Up;
    else if (LiesInACeiling(entry, up))
        heading = -entry.Up;
    return YawOfDirection(WorldToFrame(gravity, heading));
}

// Follows UpPast and RelocationKeepingUp in movement/LinkTraversal.cpp, which cannot be called without a live entity.
// LinkArrival.IsWhatACharacterHasAfterReallyGoingThrough holds this to them.
Stance PastTheLink(const WorldLink& link, const ApertureFrame& entry, const ApertureFrame& exit, const Stance& before)
{
    const Quatf turn = ApertureMapping(entry, exit).Rotation;
    if (link.Gravity == LinkGravity::Carried)
        return { CarriedGravityFrame(before.Gravity, turn), before.Yaw };
    const Quatf aimTurn = AimRotationThrough(turn, entry.Normal, UpOf(before.Gravity));
    const TurnedAim look =
        TurnedLook(LookOrientation{ .Yaw = before.Yaw }, TurnInFrame(before.Gravity, aimTurn));
    return { before.Gravity, look.Aim.Yaw };
}

// A link does not say how somebody stood going in. They stood by the World's down, but for an opening in a ceiling
// that would leave them on something too steep to be a floor: only somebody already on a wall walks into that.
Stance StanceOnArrival(const WorldLink& link, const ApertureFrame& entry, const ApertureFrame& exit)
{
    const auto arrivalOfOneWhoStoodBy = [&](const GravityFrame& gravity) {
        return PastTheLink(link, entry, exit, { gravity, YawWalkingInto(entry, gravity) });
    };
    const Stance stoodByTheWorldsDown = arrivalOfOneWhoStoodBy(GravityFrame{});
    const bool entryIsInACeiling = LiesInACeiling(entry, Vec3d::Up());
    const bool leftTooSteepForAFloor = UpOf(stoodByTheWorldsDown.Gravity).Y < ApertureTolerance::FacesUp;
    if (!entryIsInACeiling || !leftTooSteepForAFloor)
        return stoodByTheWorldsDown;
    const GravityFrame alongTheOpening{ ShortestTurnFromUp(entry.Up) };
    return arrivalOfOneWhoStoodBy(alongTheOpening);
}

// Their feet are on the lowest edge of the opening, or over its middle where it lies in their floor or ceiling.
// All of them is clear of it.
Vec3d CentreJustOutside(const ApertureFrame& exit, const Vec3d& up, const CharacterController& person)
{
    constexpr float clearance = ApertureTolerance::ClearHysteresis;
    const float middleToLowestEdge =
        std::abs(up.Dot(exit.Right)) * exit.HalfExtents.X + std::abs(up.Dot(exit.Up)) * exit.HalfExtents.Y;
    const Vec3d upLaidInTheOpening = ProjectOntoPlane(up, exit.Normal);
    const Vec3d centre = exit.Origin + upLaidInTheOpening * (CapsuleHalfHeight(person) - middleToLowestEdge);

    const Vec3d toHead = up * CapsuleHalfSegment(person);
    const ApertureInterval body = CapsuleSupportInterval(exit, centre - toHead, centre + toHead, person.Radius);
    return centre + exit.Normal * (clearance - body.Near);
}

StandsOn GroundUnder(const Vec3d& up)
{
    const Vec3d& normalOfTheGround = up;
    switch (TiltOf(normalOfTheGround))
    {
    case FaceTilt::Upright: return StandsOn::Wall;
    case FaceTilt::FloorOrCeiling: return up.Y > 0.0f ? StandsOn::Floor : StandsOn::Ceiling;
    case FaceTilt::Sloped: break;
    }
    return StandsOn::Slope;
}
}

std::string_view WordsForGround(StandsOn ground)
{
    switch (ground)
    {
    case StandsOn::Floor: return "the floor";
    case StandsOn::Wall: return "a wall";
    case StandsOn::Ceiling: return "the ceiling";
    case StandsOn::Slope: break;
    }
    return "a slope";
}

std::optional<ExpectedArrival> ExpectedArrivalAt(const WorldLink& link, const LinkEndFrames& ends, DockSide end,
                                                 const CharacterController& person)
{
    if (!LetsTravellerOut(end, link.Directions))
        return std::nullopt;
    const ApertureFrame& exit = ends.At(end);
    const Stance stance = StanceOnArrival(link, ends.At(OtherSide(end)), exit);
    const Vec3d up = UpOf(stance.Gravity);
    return ExpectedArrival{ .Pose = Transform3f{ CentreJustOutside(exit, up, person),
                                                 StandingRotation(stance.Gravity, stance.Yaw), Vec3d::One() },
                            .Ground = GroundUnder(up) };
}
