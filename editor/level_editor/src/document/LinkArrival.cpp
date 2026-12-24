#include "LinkArrival.h"

#include <controller/LookOrientation.h>
#include <math/geometry/3d/AimAngles.h>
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

Stance WalkingInto(const ApertureFrame& entry, const GravityFrame& gravity)
{
    const float facesUp = entry.Normal.Dot(UpOf(gravity));
    const bool noLevelWayIn = std::abs(facesUp) >= ApertureTolerance::FacesUp;
    // Towards the top of an opening in a floor, and away from the top of one in a ceiling: either way they come out
    // of a wall facing away from it.
    const Vec3d heading = noLevelWayIn ? entry.Up * facesUp : -entry.Normal;
    return { gravity, YawOfDirection(WorldToFrame(gravity, heading)) };
}

// As ArrivalThrough and the two relocations it chooses between do it, movement/LinkTraversal.cpp.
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

// A link does not say how somebody stood going in. They stand by the World's down, but for an opening in a ceiling
// that would tilt them: only somebody already on a wall walks into that, standing along the opening's own up.
Stance StanceOnArrival(const WorldLink& link, const ApertureFrame& entry, const ApertureFrame& exit)
{
    const Stance byTheWorld = PastTheLink(link, entry, exit, WalkingInto(entry, GravityFrame{}));
    const bool walkedInAlongAWall =
        ApertureFacesUp(entry, Vec3d::Down()) && !FallsAsTheWorldDoes(byTheWorld.Gravity);
    if (!walkedInAlongAWall)
        return byTheWorld;
    return PastTheLink(link, entry, exit, WalkingInto(entry, GravityFrame{ ShortestTurnFromUp(entry.Up) }));
}

// With their feet on the lowest edge of the opening as they stand, or over its middle where it is their floor or
// ceiling, and moved out until all of them is clear of it.
Vec3d CentreJustOutside(const ApertureFrame& exit, const Vec3d& up, const CharacterController& person)
{
    const float middleToLowestEdge =
        std::abs(up.Dot(exit.Right)) * exit.HalfExtents.X + std::abs(up.Dot(exit.Up)) * exit.HalfExtents.Y;
    const Vec3d upAlongTheOpening = up - exit.Normal * up.Dot(exit.Normal);
    const Vec3d centre = exit.Origin + upAlongTheOpening * (CapsuleHalfHeight(person) - middleToLowestEdge);

    const Vec3d toHead = up * CapsuleHalfSegment(person);
    const ApertureInterval body = CapsuleSupportInterval(exit, centre - toHead, centre + toHead, person.Radius);
    return centre + exit.Normal * (ApertureTolerance::ClearHysteresis - body.Near);
}
}

std::optional<LinkArrival> ArrivalThrough(const WorldLink& link, const LinkEndFrames& ends, DockSide entered,
                                          const CharacterController& person)
{
    if (!LetsTravellerIn(entered, link.Directions))
        return std::nullopt;
    const bool intoA = entered == DockSide::A;
    const ApertureFrame& entry = intoA ? ends.A : ends.B;
    const ApertureFrame& exit = intoA ? ends.B : ends.A;
    const Stance stance = StanceOnArrival(link, entry, exit);
    const Vec3d up = UpOf(stance.Gravity);
    return LinkArrival{ .Pose = Transform3f{ CentreJustOutside(exit, up, person),
                                             StandingRotation(stance.Gravity, stance.Yaw), Vec3d::One() },
                        .Up = up };
}
