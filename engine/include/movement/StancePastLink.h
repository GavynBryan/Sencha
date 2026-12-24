#pragma once

#include <controller/LookOrientation.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <world/GravityFrame.h>
#include <zone/WorldConnectionComponents.h>

// How somebody stands and looks once a link has carried them: docs/zone/links.md, "Crossing upright" and
// "Carrying gravity".
struct StancePastLink
{
    GravityFrame Gravity{};
    // The new yaw and pitch, measured in `Gravity`, and how far the yaw changed.
    TurnedAim Look{};
    // The turn, in world space, that the new yaw and pitch were worked out from. The identity where the link carried
    // their gravity: yaw and pitch then keep their numbers, and it is `Gravity` that turned.
    Quatf AimRotation = Quatf::Identity();
};

// `gravity` and `look` are theirs before the link. `mappingRotation` turns the space in front of the opening they go
// into onto the space past the link, and `entryNormal` is the way that opening faces.
[[nodiscard]] StancePastLink StancePast(LinkGravity linkGravity, const Quatf& mappingRotation, const Vec3d& entryNormal,
                                        const GravityFrame& gravity, const LookOrientation& look);
