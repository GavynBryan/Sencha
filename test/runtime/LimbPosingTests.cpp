// What one tick of limbs does to one pose, with the ground and the goals given (docs/gameplay/anatomy.md, "Limbs").

#include "LimbFigures.h"

#include <anatomy/LimbPosing.h>
#include <math/Angle.h>
#include <math/geometry/3d/SwingTwist.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <random>

using namespace LimbFigures;

namespace
{
// A pose of the walker, moved by its limbs without a world.
struct Posed : Walkers
{
    const AnatomyBinding* Anatomy = nullptr;
    PosedLimbs State{};
    LimbPoseScratch Scratch{};
    LimbPoseInput Input{};
    std::vector<Transform3f> Clip;
    std::vector<Transform3f> Pose;

    Posed()
    {
        Anatomy = Entities.GetResource<AnatomyBindings>().Resolve(Bound(Rig).Anatomy, Bound(Rig).Skeleton, Entities);
        for (const SkeletonJoint& joint : Bones().Joints)
            Clip.push_back({ joint.BindTranslation, joint.BindRotation, joint.BindScale });
        Input = { .Anatomy = Anatomy, .Skeleton = &Bones(), .State = &State, .Seconds = 1.0f / 60.0f };
    }

    std::size_t Limb(std::string_view name) const
    {
        return static_cast<std::size_t>(
            std::ranges::find(Anatomy->Limbs, name, &AnatomyBoundLimb::Name) - Anatomy->Limbs.begin());
    }

    void StandOn(float height)
    {
        for (const std::string_view leg : { "leg_l", "leg_r" })
            Input.Aims[Limb(leg)] = { .Goal = 1, .Point = Vec3d(0.0f, height, 0.0f), .Normal = Vec3d::Up() };
    }

    void Tick(int ticks = 1)
    {
        for (int tick = 0; tick < ticks; ++tick)
        {
            Pose = Clip;
            Input.Pose = Pose;
            PoseLimbs(Input, Scratch);
        }
    }

    Vec3d SoleOf(std::span<const Transform3f> pose, std::size_t foot)
    {
        return PosedModelTransform(Bones(), pose, foot).TransformPoint(kFootCentre - Vec3d(0.0f, kFootHalf.Y, 0.0f));
    }

    void ExpectLimbsWithinTheirRanges()
    {
        constexpr float kSlack = 5.0e-3f;
        for (const AnatomyBoundLimb& limb : Anatomy->Limbs)
            for (const AnatomyBoundBend& bend : limb.Bends)
            {
                const auto turnOf = [&](std::size_t joint) {
                    return Transform3f::FromMat4(PosedModelTransform(Bones(), Pose, joint)).Rotation;
                };
                const Quatf turn = (turnOf(bend.Holder) * bend.Rest).Conjugate() * turnOf(bend.Joint);
                const float twist = TwistAbout(turn, bend.Range.Axis);
                EXPECT_GE(twist, bend.Range.MinTurn - kSlack) << limb.Name << " joint " << bend.Joint;
                EXPECT_LE(twist, bend.Range.MaxTurn + kSlack) << limb.Name << " joint " << bend.Joint;
                const AxisLean lean = LeanOf(turn, bend.Range.Axis, bend.Range.Toward);
                const float most =
                    bend.Range.Kind == JointRangeKind::Cone ? MostLean(SwingLimitOf(bend.Range), lean.Way) : 0.0f;
                EXPECT_LE(lean.Angle, most + kSlack) << limb.Name << " joint " << bend.Joint;
            }
    }
};
} // namespace

TEST(LimbPosing, AFootKeepsTheHeightItsClipLiftsItTo)
{
    Posed walker;
    walker.Clip[kThighL].Rotation = Quatf::FromAxisAngle(Vec3d::Right(), 0.7f);
    walker.Clip[kShinL].Rotation = Quatf::FromAxisAngle(Vec3d::Right(), -1.0f);
    const float lifted = walker.SoleOf(walker.Clip, kFootL).Y;
    ASSERT_GT(lifted, 0.1f);
    walker.StandOn(-0.15f);
    walker.Tick(120);
    EXPECT_NEAR(walker.SoleOf(walker.Pose, kFootL).Y, lifted - 0.15f, 2.0e-3f);
    EXPECT_NEAR(walker.SoleOf(walker.Pose, kFootR).Y, -0.15f, 2.0e-3f);
    EXPECT_NEAR(walker.Pose[kHips].Position.Y, 0.75f, 2.0e-3f);
}

TEST(LimbPosing, NothingToDoLeavesThePoseToTheBit)
{
    Posed walker;
    walker.Tick(3);
    for (std::size_t joint = 0; joint < walker.Pose.size(); ++joint)
    {
        EXPECT_EQ(walker.Pose[joint].Position, walker.Clip[joint].Position);
        EXPECT_EQ(walker.Pose[joint].Rotation, walker.Clip[joint].Rotation);
    }
}

TEST(LimbPosing, NoLimbLeavesItsRangesWhateverItIsAsked)
{
    std::mt19937 random(7);
    std::uniform_real_distribution<float> spread(-1.0f, 1.0f);
    const auto somewhere = [&](float reach) { return Vec3d(spread(random), spread(random), spread(random)) * reach; };
    Posed walker;
    for (int trial = 0; trial < 200; ++trial)
    {
        walker.State = {};
        for (const std::string_view leg : { "leg_l", "leg_r" })
            walker.Input.Aims[walker.Limb(leg)] = { .Goal = 1, .Point = Vec3d(0.0f, 0.3f * spread(random), 0.0f),
                                                      .Normal = (Vec3d::Up() * 2.0f + somewhere(1.0f)).Normalized() };
        walker.Input.Aims[walker.Limb("head")] = { .Goal = 1, .Point = somewhere(5.0f), .Normal = Vec3d::Up() };
        walker.Input.Aims[walker.Limb("arm")] = { .Goal = 1, .Point = somewhere(2.0f), .Normal = Vec3d::Up() };
        walker.Tick(120);
        walker.ExpectLimbsWithinTheirRanges();
        if (HasFailure())
            return;
    }
}

TEST(LimbPosing, AHandGoesFromOneGoalToTheNextWithoutAJump)
{
    Posed walker;
    const std::size_t arm = walker.Limb("arm");
    const auto hand = [&] { return PosedModelTransform(walker.Bones(), walker.Pose, kHand).TransformPoint(Vec3d::Zero()); };
    walker.Input.Aims[arm] = { .Goal = 1, .Point = Vec3d(0.4f, 1.0f, -0.3f), .Normal = Vec3d::Up() };
    walker.Tick(120);
    Vec3d last = hand();
    walker.Input.Aims[arm] = { .Goal = 2, .Point = Vec3d(0.1f, 1.4f, -0.35f), .Normal = Vec3d::Up() };
    for (int tick = 0; tick < 120; ++tick)
    {
        walker.Tick();
        EXPECT_LT((hand() - last).Magnitude(), 0.08f) << tick;
        last = hand();
    }
    EXPECT_LT((last - Vec3d(0.1f, 1.4f, -0.35f)).Magnitude(), 3.0e-3f);
}
