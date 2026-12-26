#pragma once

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
    const AnimationClipData* Clip = nullptr;
};

// How every joint is turned in moments all along some clips, in the model's space.
struct PosedMoments
{
    std::vector<Quatf> Bound; // one for each joint, as bound
    std::vector<Quatf> Turns; // the same for each moment in turn
    std::vector<std::string> Clips;
    std::vector<std::size_t> ClipOf; // of each moment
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
    float Lean = 0.0f;  // of the axis itself
    std::size_t LeastAt = 0;
    std::size_t MostAt = 0;
    std::size_t LeanAt = 0;
};
[[nodiscard]] UsedBend BendAbout(const Vec3d& axis, std::span<const Quatf> turns);
// What the moments use of each part's joint. Nothing for one that hangs from nothing or is on no bone.
[[nodiscard]] std::vector<UsedBend> BendsUsed(const AnatomyData& body,
                                              std::span<const std::optional<std::uint16_t>> bones,
                                              const PosedMoments& moments);

// How far a use goes past what a joint allows, in radians, and at which turn. A stiff one is never past it: nothing
// solves it.
struct PastLimit
{
    float By = 0.0f;
    std::size_t At = 0;
};
[[nodiscard]] PastLimit PastLimitOf(const AnatomyJoint& joint, const UsedBend& used);
// The joint allowing all of the use, each limit it is past moved out to the next whole degree.
[[nodiscard]] AnatomyJoint WidenedTo(AnatomyJoint joint, const UsedBend& used);

// `along` is the way the part lies from its bone, in it. A hinge about the one axis its turns are all about, else a
// cone, with room to spare; a modest cone where nothing turns it.
[[nodiscard]] AnatomyJoint GuessedJoint(const Vec3d& along, std::span<const Quatf> turns);
[[nodiscard]] Vec3d LiesAlong(const CollisionShape& shape);
[[nodiscard]] Vec3d LiesAlong(const AnatomyPart& part);
void GuessJoints(AnatomyFit& fit, const PosedMoments& moments);
