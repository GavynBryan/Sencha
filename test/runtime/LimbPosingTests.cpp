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

    explicit Posed(const std::string& anatomy = WalkerAnatomy())
        : Walkers(0, anatomy)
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

    // Looks at a point five metres off, so many degrees to the left of ahead and up.
    void LookAt(float yaw, float pitch, std::uint32_t goal = 1)
    {
        const Vec3d head = PosedModelTransform(Bones(), Clip, kHeadJoint).TransformPoint(Vec3d::Zero());
        const Quatf way = Quatf::FromPitchYawRoll(ToRadians(pitch), ToRadians(yaw), 0.0f);
        Input.Aims[Limb("head")] = { .Goal = goal, .Point = head + way.RotateVector(Vec3d::Forward()) * 5.0f,
                                     .Normal = Vec3d::Up() };
    }

    // Which way the head faces, in the same degrees.
    std::pair<float, float> Looking()
    {
        const Vec3d facing = Transform3f::FromMat4(PosedModelTransform(Bones(), Pose, kHeadJoint))
                                 .Rotation.RotateVector(Vec3d::Forward());
        return { ToDegrees(std::atan2(-facing.X, -facing.Z)), ToDegrees(std::asin(std::clamp(facing.Y, -1.0f, 1.0f))) };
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
// The walker with a head that turns by itself, by the joint given.
std::string WithNeck(std::string_view joint)
{
    std::string anatomy = WalkerAnatomy(R"([ { "name": "head", "tip": "head", "does": "looks" } ])");
    constexpr std::string_view cone = R"({ "type": "cone", "axis": [0,1,0], "swing": 40, "min": -50, "max": 50 })";
    anatomy.replace(anatomy.find(cone), cone.size(), joint);
    return anatomy;
}
} // namespace

TEST(LimbPosing, AHeadThatCannotPitchTurnsAsFarAsItCan)
{
    for (const auto& [yaw, pitch] : { std::pair{ 60.0f, 5.0f }, std::pair{ 60.0f, 20.0f }, std::pair{ 90.0f, 30.0f } })
    {
        Posed walker(WithNeck(R"({ "type": "hinge", "axis": [0,1,0], "min": -120, "max": 120 })"));
        walker.LookAt(yaw, pitch);
        walker.Tick(240);
        EXPECT_NEAR(walker.Looking().first, yaw, 3.0f) << yaw << " " << pitch;
        EXPECT_NEAR(walker.Looking().second, 0.0f, 3.0f) << yaw << " " << pitch;
    }
}

TEST(LimbPosing, AHeadInATightConeTurnsAsFarAsItCan)
{
    Posed walker(WithNeck(R"({ "type": "cone", "axis": [0,1,0], "swing": 5, "min": -120, "max": 120 })"));
    for (const auto& [yaw, pitch] : { std::pair{ 60.0f, 30.0f }, std::pair{ -90.0f, 40.0f } })
    {
        walker.LookAt(yaw, pitch, walker.State.Limbs[0].Goal + 1);
        walker.Tick(240);
        EXPECT_NEAR(walker.Looking().first, yaw, 3.0f) << yaw << " " << pitch;
        EXPECT_NEAR(walker.Looking().second, 5.0f, 3.0f) << yaw << " " << pitch;
    }
}

// The chest and the head turn seventy degrees between them.
TEST(LimbPosing, ATargetPassingBehindDoesNotFlipTheHead)
{
    for (const float seconds : { 0.15f, 0.0f })
    {
        Posed walker;
        walker.Input.Times.Look = seconds;
        walker.LookAt(90.0f, 0.0f);
        walker.Tick(120);
        for (int yaw = 90; yaw <= 195; ++yaw)
        {
            walker.LookAt(static_cast<float>(yaw), 0.0f);
            walker.Tick();
            EXPECT_GT(walker.Looking().first, 60.0f) << yaw << " at " << seconds;
        }
        walker.Tick(120);
        EXPECT_GT(walker.Looking().first, 60.0f) << "it stays over the shoulder it is turned to, at " << seconds;
        walker.LookAt(-90.0f, 0.0f);
        walker.Tick(240);
        EXPECT_NEAR(walker.Looking().first, -70.0f, 4.0f) << "and goes round once the other way is shorter";
    }
}

TEST(LimbPosing, ATargetWanderingOverheadDoesNotTurnTheHeadRound)
{
    Posed walker;
    for (const float yaw : { 10.0f, 170.0f, -120.0f, 60.0f })
    {
        walker.LookAt(yaw, 85.0f);
        walker.Tick(60);
        EXPECT_NEAR(walker.Looking().first, 0.0f, 5.0f) << yaw;
        EXPECT_GT(walker.Looking().second, 25.0f) << yaw;
    }
    walker.LookAt(30.0f, 0.0f);
    walker.Tick(120);
    walker.LookAt(-120.0f, 85.0f);
    for (int tick = 0; tick < 120; ++tick)
    {
        walker.Tick();
        EXPECT_GT(walker.Looking().first, -5.0f) << "it lifts, and does not go round to where the target stands";
    }
    EXPECT_GT(walker.Looking().second, 25.0f);
}

// An update of a reach, or a place seen through an opening giving way to the direct one, moves the same goal.
TEST(LimbPosing, AHandDoesNotJumpWhenItsGoalIsMoved)
{
    Posed walker;
    const std::size_t arm = walker.Limb("arm");
    const auto hand = [&] { return PosedModelTransform(walker.Bones(), walker.Pose, kHand).TransformPoint(Vec3d::Zero()); };
    const Vec3d first(0.4f, 1.0f, -0.3f);
    const Vec3d second(0.1f, 1.4f, -0.35f);
    walker.Input.Aims[arm] = { .Goal = 1, .Point = first, .Normal = Vec3d::Up() };
    walker.Tick(120);
    for (const Vec3d& moved : { second, first })
    {
        walker.Input.Aims[arm].Point = moved;
        Vec3d last = hand();
        for (int tick = 0; tick < 120; ++tick)
        {
            walker.Tick();
            // What the limb could follow in a tick, and its share of the rest.
            EXPECT_LT((hand() - last).Magnitude(), 0.12f) << tick;
            last = hand();
        }
        EXPECT_LT((last - moved).Magnitude(), 3.0e-3f);
    }
}

TEST(LimbPosing, AHandIsNotHeldBackFromATargetThatOnlyMoves)
{
    Posed walker;
    const std::size_t arm = walker.Limb("arm");
    Vec3d at(0.1f, 1.2f, -0.35f);
    walker.Input.Aims[arm] = { .Goal = 1, .Point = at, .Normal = Vec3d::Up() };
    walker.Tick(120);
    for (int tick = 0; tick < 30; ++tick)
    {
        at.X += 0.01f; // 0.6 m/s
        walker.Input.Aims[arm].Point = at;
        walker.Tick();
        EXPECT_LT((PosedModelTransform(walker.Bones(), walker.Pose, kHand).TransformPoint(Vec3d::Zero()) - at).Magnitude(),
                  3.0e-3f)
            << tick;
    }
}

// Gravity turns a quarter round and the body is left as it was: ground kept against the old up is no ground under
// the new one, only a height.
TEST(LimbPosing, ANewUpStartsTheGroundAgainFromWhatWasShown)
{
    Posed walker;
    walker.StandOn(-0.15f);
    walker.Tick(120);
    const auto movedBy = [&] { return (walker.Pose[kHips].Position - walker.Clip[kHips].Position).Magnitude(); };
    ASSERT_NEAR(movedBy(), 0.15f, 2.0e-3f);
    walker.Input.Up = Vec3d::Right();
    walker.Input.Aims = {};
    float last = movedBy();
    for (int tick = 0; tick < 120; ++tick)
    {
        walker.Tick();
        EXPECT_LE(movedBy(), last + 1.0e-4f) << tick;
        EXPECT_GT(movedBy(), last - 0.03f) << "it eases, tick " << tick;
        last = movedBy();
        for (const Transform3f& joint : walker.Pose)
            ASSERT_TRUE(std::isfinite(joint.Position.X + joint.Rotation.W)) << tick;
    }
    EXPECT_NEAR(last, 0.0f, 1.0e-3f);
}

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
