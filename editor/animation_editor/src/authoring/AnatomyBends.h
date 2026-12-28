#pragma once

#include "authoring/AnatomyCones.h"

#include <anatomy/AnatomyData.h>
#include <math/Quat.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

struct AnatomyFit;
struct AnimationClipData;
struct SkeletonData;

// A clip by what it is called where somebody reads of it.
struct NamedClip
{
    std::string Name;
    std::string Path;
    const AnimationClipData* Clip = nullptr;
};

struct ClipMoment
{
    std::string Clip; // by its name
    std::string Path;
    float Seconds = 0.0f; // into it
};

// How every joint is turned in moments all along some clips, in the model's space.
struct PosedMoments
{
    std::vector<Quatf> Bound; // one for each joint, as bound
    std::vector<Quatf> Turns; // the same for each moment in turn
    std::vector<ClipMoment> When; // of each moment
};
[[nodiscard]] PosedMoments MomentsOf(const SkeletonData& skeleton, std::span<const NamedClip> clips);

// One moment of a part against what it hangs from: the turn from the bind pose, in the part's bone.
[[nodiscard]] Quatf TurnFromBound(const Quatf& bone, const Quatf& held, const Quatf& boundBone, const Quatf& boundHeld);
[[nodiscard]] std::vector<Quatf> TurnsAgainst(const PosedMoments& moments, std::uint16_t bone, std::uint16_t held);

// What turns use of a joint, in radians, and at which of them they use the most.
struct UsedBend
{
    float Least = 0.0f; // about the axis, at most zero
    float Most = 0.0f;  // about the axis, at least zero
    std::size_t LeastAt = 0;
    std::size_t MostAt = 0;
    std::vector<UsedLean> Leans; // of the axis itself, the outermost
};
// `toward` is the way a lean's own way is measured from, square to the axis.
[[nodiscard]] UsedBend BendAbout(const Vec3d& axis, const Vec3d& toward, std::span<const Quatf> turns);
// What the moments use of each part's joint. Nothing for one that hangs from nothing or is on no bone.
[[nodiscard]] std::vector<UsedBend> BendsUsed(const AnatomyData& body,
                                              std::span<const std::optional<std::uint16_t>> bones,
                                              const PosedMoments& moments);

// How far a use goes past a limit, in radians, and at which turn. None is zero, and so is less than is worth saying.
struct PastLimit
{
    float By = 0.0f;
    std::size_t At = 0;

    explicit operator bool() const { return By > 0.0f; }
};
struct PastLimits
{
    PastLimit Back; // about the axis, past the least turn
    PastLimit On;   // about it, past the most
    PastLimit Lean;

    [[nodiscard]] PastLimit Furthest() const;
};
// A stiff joint is never past its limits: nothing solves it.
[[nodiscard]] PastLimits PastLimitsOf(const AnatomyJoint& joint, const UsedBend& used);
// The joint allowing all of the use, each limit it is past moved out to the next whole degree.
[[nodiscard]] AnatomyJoint WidenedTo(AnatomyJoint joint, const UsedBend& used);
// One limit put there, or as near as leaves a hinge the least room it can be made with.
void SetJointLimit(AnatomyJoint& joint, float AnatomyJoint::* limit, float radians);

// As wide every way.
[[nodiscard]] AnatomyJoint RoundCone(const Vec3d& axis, float minTurn, float maxTurn, float swing);
// `along` is the way the part lies from its bone, in it. A hinge about the one axis its turns are all about, else a
// cone, with room to spare; a modest cone where nothing turns it.
[[nodiscard]] AnatomyJoint GuessedJoint(const Vec3d& along, std::span<const Quatf> turns);
[[nodiscard]] Vec3d LiesAlong(const CollisionShape& shape);
[[nodiscard]] Vec3d LiesAlong(const AnatomyPart& part);
void GuessJoints(AnatomyFit& fit, const PosedMoments& moments);
