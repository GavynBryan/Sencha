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
    // In their own axes there, as `Gravity` turns them.
    TurnedAim Look{};
    // What turned the look, in the world. The identity where the link carried their gravity, since a look goes with it.
    Quatf AimRotation = Quatf::Identity();
};

// `mappingRotation` is the link's from the opening entered, whose front faces `entryNormal`.
[[nodiscard]] StancePastLink StancePast(LinkGravity linkGravity, const Quatf& mappingRotation, const Vec3d& entryNormal,
                                        const GravityFrame& gravity, const LookOrientation& look);
