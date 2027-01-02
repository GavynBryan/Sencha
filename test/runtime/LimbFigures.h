#pragma once

// A character that stands on two bending legs, with an arm and a head that turn, run through the systems a host
// registers. Its rig has the ground at its origin and faces -Z.

#include "PosedFigures.h"

#include <anatomy/LimbGoalVerbs.h>
#include <anatomy/PoseGoalSystem.h>
#include <anatomy/PosedLimbs.h>
#include <anim/AnimPosePool.h>
#include <anim/AnimationClipSampling.h>
#include <math/geometry/3d/RotationVector.h>
#include <movement/components/CharacterFacts.h>
#include <world/transform/TransformHistory.h>

#include <array>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace LimbFigures
{
using namespace PosedFigures;

inline constexpr float kLegLength = 0.75f;
inline constexpr Vec3d kFootHalf(0.05f, 0.05f, 0.12f);
inline constexpr Vec3d kFootCentre(0.0f, -0.05f, -0.05f);

enum WalkerJoint : std::size_t
{
    kHips, kChestJoint, kHeadJoint, kThighL, kShinL, kFootL, kThighR, kShinR, kFootR, kUpperArm, kForearm, kHand, kWalkerJoints
};

inline SkeletonData WalkerSkeleton()
{
    const auto joint = [](std::string name, std::int32_t parent, const Vec3d& at) {
        SkeletonJoint made;
        made.Name = std::move(name);
        made.ParentIndex = parent;
        made.BindTranslation = at;
        return made;
    };
    SkeletonData skeleton;
    skeleton.Joints = { joint("hips", -1, Vec3d(0.0f, 0.9f, 0.0f)), joint("chest", kHips, kChest),
                        joint("head", kChestJoint, kHead - kChest) };
    for (const float side : { -1.0f, 1.0f })
    {
        const auto thigh = static_cast<std::int32_t>(skeleton.Joints.size());
        const std::string name = side < 0.0f ? "_l" : "_r";
        skeleton.Joints.push_back(joint("thigh" + name, kHips, Vec3d(0.15f * side, -0.05f, 0.0f)));
        skeleton.Joints.push_back(joint("shin" + name, thigh, Vec3d(0.0f, -0.4f, -0.05f)));
        skeleton.Joints.push_back(joint("foot" + name, thigh + 1, Vec3d(0.0f, -0.35f, 0.05f)));
    }
    skeleton.Joints.push_back(joint("upper_arm", kChestJoint, Vec3d(0.25f, 0.15f, 0.0f)));
    skeleton.Joints.push_back(joint("forearm", kUpperArm, Vec3d(0.0f, -0.3f, 0.02f)));
    skeleton.Joints.push_back(joint("hand", kForearm, Vec3d(0.0f, -0.25f, -0.02f)));
    return skeleton;
}

inline constexpr std::string_view kWalkerLimbs = R"([
    { "name": "leg_l", "tip": "foot_l", "does": "plants" }, { "name": "leg_r", "tip": "foot_r", "does": "plants" },
    { "name": "head", "tip": "head", "from": "chest", "does": "looks" },
    { "name": "arm", "tip": "hand", "does": "reaches" } ])";

inline std::string WalkerAnatomy(std::string_view limbs = kWalkerLimbs)
{
    const auto part = [](std::string_view name, std::string_view from, std::string_view joint, std::string_view shape) {
        return std::format(R"({{ "name": "{0}", "bone": "{0}", {1} {2} "shapes": [ {3} ] }},)", name,
                           from.empty() ? std::string() : std::format(R"("hangs_from": "{}",)", from),
                           joint.empty() ? std::string() : std::format(R"("joint": {},)", joint), shape);
    };
    constexpr std::string_view ball = R"({ "type": "sphere", "radius": 0.06 })";
    std::string parts = part("hips", "", "", ball)
        + part("chest", "hips", R"({ "type": "cone", "axis": [0,1,0], "swing": 20, "min": -20, "max": 20 })", ball)
        + part("head", "chest", R"({ "type": "cone", "axis": [0,1,0], "swing": 40, "min": -50, "max": 50 })", ball);
    for (const std::string side : { "_l", "_r" })
        parts += part("thigh" + side, "hips",
                      R"({ "type": "cone", "axis": [0,-1,0], "swing": 100, "swing_across": 40, "toward": [0,0,-1],
                           "min": -30, "max": 30 })", ball)
            + part("shin" + side, "thigh" + side, R"({ "type": "hinge", "axis": [1,0,0], "min": -130, "max": 10 })", ball)
            + part("foot" + side, "shin" + side,
                   R"({ "type": "cone", "axis": [0,-1,0], "swing": 60, "min": -10, "max": 10 })",
                   R"({ "type": "box", "half_extents": [0.05, 0.05, 0.12], "center": [0, -0.05, -0.05] })");
    parts += part("upper_arm", "chest", R"({ "type": "cone", "axis": [0,-1,0], "swing": 150, "min": -90, "max": 90 })", ball)
        + part("forearm", "upper_arm", R"({ "type": "hinge", "axis": [1,0,0], "min": -5, "max": 140 })", ball)
        + part("hand", "forearm", "", ball);
    parts.pop_back();
    return std::format(R"({{ "skeleton": "{}", "mass": 70, "parts": [ {} ], "limbs": {} }})", kSkeleton, parts, limbs);
}

struct Walkers : Fixture
{
    explicit Walkers(std::uint32_t workers = 0, const std::string& anatomy = WalkerAnatomy(), bool draws = false,
                     SkeletonData skeleton = WalkerSkeleton(), bool limbsFeelGround = true)
        : Fixture(draws, workers, anatomy, std::move(skeleton), limbsFeelGround)
    {
        Rig = Load("asset://figure/walker.rig.sdata", kAnimRigType,
                   R"({ "sockets": [ { "name": "grip", "joint": "hand" } ],)" + RigJson(true).substr(1));
        EXPECT_TRUE(Bound(Rig).Valid) << Describe(Bound(Rig));
    }

    // One with no capsule, which stands where it is put.
    EntityId Walker(const Vec3d& at = Vec3d::Zero(), const Quatf& turned = Quatf::Identity())
    {
        const EntityId entity = Place(at);
        SupportState stands;
        stands.Kind = SupportKind::Stable;
        Entities.AddComponent(entity, stands);
        if (!Entities.HasComponent<WorldTransformHistory>(entity))
            Entities.AddComponent(entity, WorldTransformHistory{});
        Animate(entity, Rig);
        Put(entity, at, turned);
        return entity;
    }

    void Put(EntityId entity, const Vec3d& at, const Quatf& turned = Quatf::Identity())
    {
        const Transform3f place{ at, turned, Vec3d::One() };
        Entities.TryGet<LocalTransform>(entity)->Value = place;
        Entities.TryGet<WorldTransform>(entity)->Value = place;
    }

    PhysicsBodyId Block(const Vec3d& top, const Vec3d& half, const Quatf& turned = Quatf::Identity())
    {
        BodyDesc block;
        block.Shape = CollisionShape::MakeBox(half);
        block.Position = top - turned.RotateVector(Vec3d(0.0f, half.Y, 0.0f));
        block.Rotation = turned;
        block.Layer = CollisionLayer::Static;
        return Simulation().AddBody(block);
    }

    PhysicsBodyId Ground(float height = 0.0f, const Quatf& turned = Quatf::Identity())
    {
        return Block(Vec3d(0.0f, height, 0.0f), Vec3d(20.0f, 0.5f, 20.0f), turned);
    }

    const AnimPosePool::Slot& SlotOf(EntityId entity)
    {
        const AnimPoseState* pose = std::as_const(Entities).TryGet<AnimPoseState>(entity);
        return *std::as_const(Entities).GetResource<AnimPosePool>().Find(pose->Slot, entity);
    }

    std::vector<Transform3f> PoseOf(EntityId entity) { return SlotOf(entity).Simulated.Current; }

    const SkeletonData& Bones() { return *Skeletons.Get(Bound(Rig).Skeleton); }

    // In the rig's own space.
    Mat4 Joint(EntityId entity, std::size_t joint) { return PosedModelTransform(Bones(), PoseOf(entity), joint); }

    Vec3d PlaceOf(EntityId entity, std::size_t joint)
    {
        return std::as_const(Entities).TryGet<WorldTransform>(entity)->Value.TransformPoint(
            Joint(entity, joint).TransformPoint(Vec3d::Zero()));
    }

    // The middle of the foot's sole, in the world.
    Vec3d Sole(EntityId entity, std::size_t foot)
    {
        return std::as_const(Entities).TryGet<WorldTransform>(entity)->Value.TransformPoint(
            Joint(entity, foot).TransformPoint(kFootCentre - Vec3d(0.0f, kFootHalf.Y, 0.0f)));
    }

    // Which way the sole's own up points in the world.
    Vec3d SoleUp(EntityId entity, std::size_t foot)
    {
        const Quatf turned = Transform3f::FromMat4(Joint(entity, foot)).Rotation;
        return std::as_const(Entities).TryGet<WorldTransform>(entity)->Value.Rotation.RotateVector(
            turned.RotateVector(Vec3d::Up()));
    }

    Vec3d Facing(EntityId entity, std::size_t joint)
    {
        return Transform3f::FromMat4(Joint(entity, joint)).Rotation.RotateVector(Vec3d::Forward());
    }

    const PosedLimbs* Limbs(EntityId entity) { return std::as_const(Entities).TryGetIfRegistered<PosedLimbs>(entity); }

    static VerbInvocation By(std::uint64_t holder, LeaseStep step = LeaseStep::Acquire)
    {
        VerbInvocation invocation;
        invocation.Owner = LeaseOwner{ .Entity = {}, .Key = holder };
        invocation.Step = step;
        return invocation;
    }

    LimbGoalOperations Goals() { return LimbGoalOperations(Entities); }
};
} // namespace LimbFigures
