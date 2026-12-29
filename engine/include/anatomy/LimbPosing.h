#pragma once

#include <anatomy/AnatomyData.h>
#include <anim/LimbSolver.h>
#include <math/Mat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

struct AnatomyBinding;
struct AnatomyBoundLimb;
struct PosedLimbs;
struct SkeletonData;

// What a limb is to do this tick, in the rig's own space. `Goal` is zero where there is nothing, and another number
// for another goal.
struct LimbAim
{
    std::uint32_t Goal = 0;
    Vec3d Point{};
    Vec3d Normal = Vec3d::Up(); // of the ground a foot is over
};

// Seconds in which about two thirds of what is left is made up.
struct LimbEaseTimes
{
    float Plant = 0.08f;
    float Reach = 0.15f;
    float Look = 0.15f;
};

struct LimbPoseInput
{
    const AnatomyBinding* Anatomy = nullptr;
    const SkeletonData* Skeleton = nullptr;
    std::span<Transform3f> Pose{}; // each joint from its parent, as the layers have it
    PosedLimbs* State = nullptr;
    Vec3d Up = Vec3d::Up();
    float Floor = 0.0f; // how far along `Up` the clips' own ground is
    // What takes a place that stood still in the world from last tick's own space to this one's.
    Transform3f FromLastTick = Transform3f::Identity();
    float Seconds = 0.0f; // of the entity's own time
    LimbEaseTimes Times{};
    std::array<LimbAim, kMostAnatomyLimbs> Aims{};
};

// How far above and below the clips' ground a foot finds another, as a share of its leg.
inline constexpr float kFootFindsGroundWithin = 0.45f;

// Kept between characters so that posing one allocates nothing.
struct LimbPoseScratch
{
    std::vector<Mat4> Joints{};
    std::vector<std::optional<Quatf>> Turns{}; // of each joint, once something has asked for it
    std::vector<LimbBone> Bones{};
    std::vector<Quatf> Turned{};
    std::vector<Transform3f> Moves{};
};

// Changes the pose so that each limb does what it is for, and moves its ease on.
void PoseLimbs(const LimbPoseInput& input, LimbPoseScratch& scratch);

// How far past its joint the tip's shapes go along unit `way`, with the joint as `tip` has it.
[[nodiscard]] float TipReachesAlong(const AnatomyBinding& anatomy, const AnatomyBoundLimb& limb, const Mat4& tip,
                                    const Vec3d& way);
