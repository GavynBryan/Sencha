#pragma once

#include <anatomy/AnatomyData.h>
#include <math/Quat.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

struct AnatomyFit;
struct AnimationClipData;
struct SkeletonData;

// How every joint is turned in moments all along some clips, in the model's space.
struct PosedMoments
{
    std::vector<Quatf> Bound; // one for each joint, as bound
    std::vector<Quatf> Turns; // the same for each moment in turn
};
[[nodiscard]] PosedMoments MomentsOf(const SkeletonData& skeleton, std::span<const AnimationClipData* const> clips);

// One moment of a part against what it hangs from: the turn from the bind pose, in the part's bone.
[[nodiscard]] Quatf TurnFromBound(const Quatf& bone, const Quatf& held, const Quatf& boundBone, const Quatf& boundHeld);
[[nodiscard]] std::vector<Quatf> TurnsAgainst(const PosedMoments& moments, std::uint16_t bone, std::uint16_t held);

// What turns use of a joint, in radians.
struct UsedBend
{
    float Least = 0.0f; // about the axis, at most zero
    float Most = 0.0f;  // about the axis, at least zero
    float Lean = 0.0f;  // of the axis itself
};
[[nodiscard]] UsedBend BendAbout(const Vec3d& axis, std::span<const Quatf> turns);

// How far turns go past what a joint allows, in radians. A stiff one is never past it: nothing solves it.
[[nodiscard]] float PastLimit(const AnatomyJoint& joint, std::span<const Quatf> turns);

// `along` is the way the part lies from its bone, in it. A hinge about the one axis its turns are all about, else a
// cone, with room to spare; a modest cone where nothing turns it.
[[nodiscard]] AnatomyJoint GuessedJoint(const Vec3d& along, std::span<const Quatf> turns);
[[nodiscard]] Vec3d LiesAlong(const CollisionShape& shape);
[[nodiscard]] Vec3d LiesAlong(const AnatomyPart& part);
void GuessJoints(AnatomyFit& fit, const PosedMoments& moments);
