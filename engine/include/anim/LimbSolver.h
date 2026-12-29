#pragma once

#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/JointRange.h>

#include <span>

// A bone a limb turns, as a clip has it. Every place and turn is in one space, whichever that is.
struct LimbBone
{
    Vec3d At{};     // where it turns
    Quatf Turned{}; // the bone
    Quatf Held{};   // what holds it
    Quatf Rest{};   // the bone against what holds it, as bound
    JointRange Range{};
};

struct LimbReach
{
    Quatf Upper{}; // each bone as it ends up, in the space it was given in
    Quatf Lower{};
    float Short = 0.0f; // how far from the goal the end is left
};

// Brings `end`, which the lower bone carries, as near `goal` as the two joints' ranges let it come. The clip says which
// way the limb bends; where it is straight the lower joint's own axis does.
[[nodiscard]] LimbReach ReachWithTwoBones(const LimbBone& upper, const LimbBone& lower, const Vec3d& end,
                                          const Vec3d& goal);

// Turns a chain so that unit `facing`, which its last bone carries, points as near unit `goal` as the ranges let it,
// each bone taking an even share of what is left to turn. Fills `turned` with the bones as they end up, one for each,
// and answers the radians left over. A goal straight behind is turned to about unit `up`.
[[nodiscard]] float TurnChainToFace(std::span<const LimbBone> chain, const Vec3d& facing, const Vec3d& goal,
                                    const Vec3d& up, std::span<Quatf> turned);

// The bone as near `turned` as its range lets it be while `held` holds it.
[[nodiscard]] Quatf HeldWithinRange(const LimbBone& bone, const Quatf& held, const Quatf& turned);
