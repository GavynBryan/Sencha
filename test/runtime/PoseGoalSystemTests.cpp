// Feet that find the ground, and heads and hands that follow goals (docs/gameplay/anatomy.md, "Limbs").

#include "LimbFigures.h"

#include <anatomy/AnatomyBinding.h>
#include <anim/LimbGoals.h>
#include <math/Angle.h>
#include <movement/components/MotionChannels.h>
#include <time/ActorTime.h>
#include <time/ActorTimeLeases.h>
#include <world/GravityFrame.h>
#include <world/relocation/Relocation.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>

using namespace LimbFigures;

namespace
{
constexpr int kSettled = 60; // ticks, long past every ease

float HeightAbove(const Vec3d& point, const Vec3d& on, const Vec3d& normal) { return (point - on).Dot(normal); }

void ExpectNear(const Vec3d& a, const Vec3d& b, float within)
{
    EXPECT_LE((a - b).Magnitude(), within) << a.X << " " << a.Y << " " << a.Z << " is not " << b.X << " " << b.Y << " " << b.Z;
}

// What a verb answered: accepted, or the refusal.
LimbGoalRefusal Said(const VerbRefusal<LimbGoalRefusal>& answer)
{
    const VerbAnswer said = answer.Answer();
    EXPECT_TRUE(said.Accepted() || said.Status == VerbAdmission::Refused);
    return static_cast<LimbGoalRefusal>(said.Detail);
}

bool SamePose(const std::vector<Transform3f>& a, const std::vector<Transform3f>& b)
{
    return std::ranges::equal(a, b, [](const Transform3f& one, const Transform3f& other) {
        return one.Position == other.Position && one.Rotation == other.Rotation && one.Scale == other.Scale;
    });
}
} // namespace

TEST(PoseGoals, OnLevelGroundTheClipsPoseIsKept)
{
    Walkers scene;
    (void)scene.Ground();
    const EntityId someone = scene.Walker();
    scene.RunTicks(1);
    ASSERT_NE(scene.Limbs(someone), nullptr);
    scene.RunTicks(kSettled);
    ExpectNear(scene.PlaceOf(someone, kHips), Vec3d(0.0f, 0.9f, 0.0f), 1.0e-3f);
    for (const std::size_t foot : { kFootL, kFootR })
        EXPECT_NEAR(scene.Sole(someone, foot).Y, 0.0f, 1.0e-3f);
}

TEST(PoseGoals, AFootOnAStepStandsOnItAndTheOtherStaysDown)
{
    Walkers scene;
    (void)scene.Ground();
    (void)scene.Block(Vec3d(0.65f, 0.2f, 0.0f), Vec3d(0.6f, 0.1f, 1.0f)); // under the right foot
    const EntityId someone = scene.Walker();
    scene.RunTicks(kSettled);
    EXPECT_NEAR(scene.Sole(someone, kFootR).Y, 0.2f, 2.0e-3f);
    EXPECT_NEAR(scene.Sole(someone, kFootL).Y, 0.0f, 2.0e-3f);
    EXPECT_NEAR(scene.PlaceOf(someone, kHips).Y, 0.9f, 2.0e-3f) << "the body stays over the lower foot";
}

TEST(PoseGoals, TheBodyDropsSoThatTheLowerFootReaches)
{
    Walkers scene;
    (void)scene.Ground(-0.2f);
    (void)scene.Block(Vec3d(0.65f, 0.0f, 0.0f), Vec3d(0.6f, 0.1f, 1.0f));
    const EntityId someone = scene.Walker();
    scene.RunTicks(kSettled);
    EXPECT_NEAR(scene.PlaceOf(someone, kHips).Y, 0.7f, 2.0e-3f);
    EXPECT_NEAR(scene.Sole(someone, kFootL).Y, -0.2f, 2.0e-3f);
    EXPECT_NEAR(scene.Sole(someone, kFootR).Y, 0.0f, 2.0e-3f);
}

TEST(PoseGoals, FeetLieAlongASlope)
{
    const Quatf slope = Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(15.0f));
    const Vec3d normal = slope.RotateVector(Vec3d::Up());
    Walkers scene;
    (void)scene.Ground(0.0f, slope);
    const EntityId someone = scene.Walker();
    scene.RunTicks(kSettled);
    for (const std::size_t foot : { kFootL, kFootR })
    {
        EXPECT_GT(scene.SoleUp(someone, foot).Dot(normal), std::cos(ToRadians(1.0f)));
        EXPECT_NEAR(HeightAbove(scene.Sole(someone, foot), Vec3d::Zero(), normal), 0.0f, 5.0e-3f);
    }
}

TEST(PoseGoals, AFootOverALedgeIsNotDraggedDown)
{
    Walkers scene;
    (void)scene.Ground(-3.0f);
    (void)scene.Block(Vec3d(0.65f, 0.0f, 0.0f), Vec3d(0.6f, 0.1f, 1.0f));
    const EntityId someone = scene.Walker();
    scene.RunTicks(kSettled);
    EXPECT_NEAR(scene.PlaceOf(someone, kHips).Y, 0.9f, 1.0e-3f);
    EXPECT_NEAR(scene.Sole(someone, kFootL).Y, 0.0f, 1.0e-3f) << "it stays as the clip has it";
}

TEST(PoseGoals, ADifferentUpFindsItsOwnGround)
{
    // It stands on a wall that faces +X, with a step under one foot.
    const Quatf turned = Quatf::FromAxisAngle(Vec3d::Forward(), ToRadians(90.0f));
    const Vec3d up = turned.RotateVector(Vec3d::Up());
    Walkers scene;
    (void)scene.Ground(0.0f, turned);
    const Vec3d right = turned.RotateVector(Vec3d::Right());
    (void)scene.Block(right * 0.65f + up * 0.2f, Vec3d(0.6f, 0.1f, 1.0f), turned);
    const EntityId someone = scene.Walker(Vec3d::Zero(), turned);
    scene.Entities.AddComponent(someone, GravityFrame{ .Rotation = turned });
    ASSERT_GT(UpOf(scene.Entities, someone).Dot(up), 0.999f);
    scene.RunTicks(kSettled);
    EXPECT_NEAR(scene.Sole(someone, kFootR).Dot(up), 0.2f, 2.0e-3f);
    EXPECT_NEAR(scene.Sole(someone, kFootL).Dot(up), 0.0f, 2.0e-3f);
}

TEST(PoseGoals, InTheAirFeetGoBackToTheClip)
{
    Walkers scene;
    (void)scene.Ground(-0.2f);
    const EntityId someone = scene.Walker();
    scene.RunTicks(kSettled);
    ASSERT_NEAR(scene.Sole(someone, kFootL).Y, -0.2f, 2.0e-3f);
    scene.Entities.TryGet<SupportState>(someone)->Kind = SupportKind::None;
    scene.RunTicks(1);
    const float after = scene.Sole(someone, kFootL).Y;
    EXPECT_GT(after, -0.2f);
    EXPECT_LT(after, -0.1f) << "it eases";
    scene.RunTicks(kSettled);
    EXPECT_NEAR(scene.Sole(someone, kFootL).Y, 0.0f, 1.0e-3f);
}

TEST(PoseGoals, AStepClimbedInOneTickDoesNotJumpTheHips)
{
    Walkers scene;
    (void)scene.Ground();
    (void)scene.Block(Vec3d(0.0f, 0.3f, -3.0f), Vec3d(4.0f, 0.15f, 2.0f)); // from z = -1 on
    const EntityId someone = scene.Walker();
    scene.RunTicks(kSettled);
    float last = scene.PlaceOf(someone, kHips).Y;
    float most = 0.0f;
    for (int tick = 1; tick <= 120; ++tick)
    {
        const float z = -static_cast<float>(tick) * 0.03f;
        scene.Put(someone, Vec3d(0.0f, z < -0.9f ? 0.3f : 0.0f, z)); // as the mover steps it up
        scene.RunTicks(1);
        const float hips = scene.PlaceOf(someone, kHips).Y;
        most = std::max(most, std::abs(hips - last));
        last = hips;
    }
    EXPECT_NEAR(last, 1.2f, 5.0e-3f);
    EXPECT_LT(most, 0.075f) << "the body climbed all of the step at once";
}

TEST(PoseGoals, AStairTheMoverClimbsStepByStepMovesTheHipsAlong)
{
    constexpr float kRise = 0.33f;
    constexpr int kSteps = 3;
    Walkers scene;
    (void)scene.Ground();
    for (int step = 1; step <= kSteps; ++step)
        (void)scene.Block(Vec3d(0.0f, kRise * static_cast<float>(step), -1.0f * static_cast<float>(step) - 5.0f),
                          Vec3d(3.0f, 0.5f * kRise * static_cast<float>(step), 5.0f));
    const EntityId mover = scene.Place(Vec3d(0.0f, 0.9f, 1.5f));
    scene.Entities.AddComponent(mover, CharacterController{});
    scene.Entities.AddComponent(mover, MotionRequest{});
    scene.Entities.AddComponent(mover, KinematicState{});
    scene.Entities.AddComponent(mover, SupportState{});
    scene.Entities.AddComponent(mover, WorldTransformHistory{});
    const EntityId rig = scene.Place(Vec3d::Zero());
    scene.Entities.TryGet<LocalTransform>(rig)->Value.Position = Vec3d(0.0f, -0.9f, 0.0f);
    scene.Entities.AddComponent(rig, Parent{ mover });
    scene.Animate(rig, scene.Rig);
    scene.RunTicks(kSettled);

    const auto heightOf = [&] { return std::as_const(scene.Entities).TryGet<WorldTransform>(mover)->Value.Position.Y; };
    float capsule = heightOf();
    float hips = scene.PlaceOf(rig, kHips).Y;
    float mostOfCapsule = 0.0f;
    float mostOfHips = 0.0f;
    for (int tick = 0; tick < 240; ++tick)
    {
        scene.Entities.TryGet<MotionRequest>(mover)->Velocity = Vec3d(0.0f, 0.0f, -1.5f);
        scene.RunTicks(1);
        mostOfCapsule = std::max(mostOfCapsule, std::abs(heightOf() - capsule));
        mostOfHips = std::max(mostOfHips, std::abs(scene.PlaceOf(rig, kHips).Y - hips));
        capsule = heightOf();
        hips = scene.PlaceOf(rig, kHips).Y;
    }
    EXPECT_NEAR(capsule, 0.9f + kRise * kSteps, 0.03f);
    EXPECT_GT(mostOfCapsule, 0.3f * kRise) << "the mover goes up with a jump";
    EXPECT_LT(mostOfHips, 0.2f * kRise);
    for (const std::size_t foot : { kFootL, kFootR })
        EXPECT_NEAR(scene.Sole(rig, foot).Y, kRise * kSteps, 5.0e-3f);
}

TEST(PoseGoals, AHeadFollowsWhatItLooksAtAndLetsGo)
{
    Walkers scene;
    (void)scene.Ground();
    const EntityId someone = scene.Walker();
    const EntityId target = scene.Place(Vec3d(-2.0f, 1.55f, -4.0f));
    scene.RunTicks(2);
    ASSERT_EQ(Said(scene.Goals().Look(Walkers::By(1), someone, target)), LimbGoalRefusal::None);
    scene.RunTicks(1);
    const Vec3d wanted = Vec3d(-2.0f, 0.0f, -4.0f).Normalized();
    const float first = scene.Facing(someone, kHeadJoint).Dot(wanted);
    EXPECT_LT(first, 0.99f) << "it eases";
    scene.RunTicks(kSettled * 2);
    EXPECT_GT(scene.Facing(someone, kHeadJoint).Dot(wanted), 0.999f);
    EXPECT_GT(scene.Facing(someone, kChestJoint).Dot(Vec3d(-1.0f, 0.0f, 0.0f)), 0.05f) << "the chest takes a share";

    ASSERT_EQ(scene.Goals().EndLook(Walkers::By(1, LeaseStep::Release)), VerbAdmission::Accepted);
    scene.RunTicks(kSettled * 2);
    ExpectNear(scene.Facing(someone, kHeadJoint), Vec3d::Forward(), 1.0e-3f);
}

TEST(PoseGoals, AHeadTurnsNoFurtherThanItsCone)
{
    Walkers scene;
    (void)scene.Ground();
    const EntityId someone = scene.Walker();
    scene.RunTicks(2);
    ASSERT_EQ(Said(scene.Goals().Look(Walkers::By(1), someone, std::nullopt, Vec3d(-3.0f, 1.55f, 3.0f))),
              LimbGoalRefusal::None);
    scene.RunTicks(kSettled * 2);
    const Vec3d facing = scene.Facing(someone, kHeadJoint);
    const float yaw = std::atan2(-facing.X, -facing.Z);
    EXPECT_NEAR(yaw, ToRadians(70.0f), ToRadians(4.0f)) << "the chest's twenty and the head's fifty";
    EXPECT_GT(facing.Y, -0.2f);
}

TEST(PoseGoals, ATargetThatHasGoneLetsGoAndTheOneBeforeItHasTheLimb)
{
    Walkers scene;
    (void)scene.Ground();
    const EntityId someone = scene.Walker();
    const EntityId left = scene.Place(Vec3d(-2.0f, 1.55f, -4.0f));
    const EntityId right = scene.Place(Vec3d(2.0f, 1.55f, -4.0f));
    scene.RunTicks(2);
    ASSERT_EQ(Said(scene.Goals().Look(Walkers::By(1), someone, left)), LimbGoalRefusal::None);
    ASSERT_EQ(Said(scene.Goals().Look(Walkers::By(2), someone, right)), LimbGoalRefusal::None);
    scene.RunTicks(kSettled * 2);
    EXPECT_GT(scene.Facing(someone, kHeadJoint).X, 0.3f) << "the latest to ask has it";
    scene.Entities.DestroyEntity(right);
    scene.RunTicks(kSettled * 2);
    EXPECT_LT(scene.Facing(someone, kHeadJoint).X, -0.3f);
    scene.Entities.DestroyEntity(left);
    scene.RunTicks(kSettled * 2);
    ExpectNear(scene.Facing(someone, kHeadJoint), Vec3d::Forward(), 1.0e-3f);
}

TEST(PoseGoals, AHandReachesAPlaceASocketAndNoFurtherThanItsArm)
{
    Walkers scene;
    (void)scene.Ground();
    const EntityId someone = scene.Walker();
    (void)scene.Block(Vec3d(0.0f, 0.2f, -0.6f), Vec3d(1.0f, 0.2f, 0.35f));
    const EntityId other = scene.Walker(Vec3d(0.0f, 0.2f, -0.3f));
    scene.RunTicks(2);
    const Vec3d near(0.2f, 1.2f, -0.3f);
    ASSERT_EQ(Said(scene.Goals().Reach(Walkers::By(1), someone, "arm", std::nullopt, std::nullopt, near)),
              LimbGoalRefusal::None);
    scene.RunTicks(kSettled * 2);
    ExpectNear(scene.PlaceOf(someone, kHand), near, 2.0e-3f);

    ASSERT_EQ(Said(scene.Goals().Reach(Walkers::By(1), someone, "arm", other, "grip")), LimbGoalRefusal::None);
    scene.RunTicks(kSettled * 2);
    ExpectNear(scene.PlaceOf(someone, kHand), scene.PlaceOf(other, kHand), 2.0e-3f);

    const Vec3d far(0.25f, 1.25f, -9.0f);
    ASSERT_EQ(Said(scene.Goals().Reach(Walkers::By(1, LeaseStep::Update), someone, "arm", std::nullopt, std::nullopt, far)),
              LimbGoalRefusal::None);
    scene.RunTicks(kSettled * 2);
    const Vec3d shoulder = scene.PlaceOf(someone, kUpperArm);
    const Vec3d along = scene.PlaceOf(someone, kHand) - shoulder;
    EXPECT_GT(along.Magnitude(), 0.53f);
    EXPECT_LT(along.Magnitude(), 0.56f);
    EXPECT_GT(along.Normalized().Dot((far - shoulder).Normalized()), 0.99f);
}

TEST(PoseGoals, RefusalsSayWhy)
{
    Walkers scene;
    (void)scene.Ground();
    const EntityId someone = scene.Walker();
    const EntityId rock = scene.Place(Vec3d(1.0f, 1.0f, -1.0f));
    scene.RunTicks(2);
    LimbGoalOperations goals = scene.Goals();
    const Vec3d point(0.0f, 1.0f, -1.0f);
    EXPECT_EQ(Said(goals.Look(Walkers::By(1), rock, std::nullopt, point)), LimbGoalRefusal::NoRig);
    EXPECT_EQ(Said(goals.Look(Walkers::By(1), someone)), LimbGoalRefusal::NoPlace);
    EXPECT_EQ(Said(goals.Look(Walkers::By(1), someone, rock, point)), LimbGoalRefusal::NoPlace);
    EXPECT_EQ(Said(goals.Look(Walkers::By(1), someone, rock, std::nullopt, "arm")), LimbGoalRefusal::NoLimb);
    EXPECT_EQ(Said(goals.Reach(Walkers::By(1), someone, "tail", rock)), LimbGoalRefusal::NoLimb);
    EXPECT_EQ(Said(goals.Reach(Walkers::By(1), someone, "arm", rock, "grip")), LimbGoalRefusal::NoSocket);
    EXPECT_EQ(Said(goals.Reach(Walkers::By(1), someone, "arm", someone, "horn")), LimbGoalRefusal::NoSocket);
    EXPECT_EQ(Said(goals.Reach(Walkers::By(1, LeaseStep::Update), someone, "arm", rock)), LimbGoalRefusal::NotHeld);
    for (std::uint64_t holder = 1; holder <= kMostLimbGoals; ++holder)
        EXPECT_EQ(Said(goals.Look(Walkers::By(holder), someone, rock)), LimbGoalRefusal::None);
    EXPECT_EQ(Said(goals.Look(Walkers::By(99), someone, rock)), LimbGoalRefusal::NoRoom);
    (void)goals.EndLook(Walkers::By(3, LeaseStep::Release));
    EXPECT_EQ(Said(goals.Look(Walkers::By(99), someone, rock)), LimbGoalRefusal::None);
}

TEST(PoseGoals, AConditionIsReadFromTheRig)
{
    Walkers scene(0, WalkerAnatomy(R"([
        { "name": "leg_l", "tip": "foot_l", "does": "plants", "when": [ { "fact": "Speed", "compare": "lt", "value": 0.1 } ] },
        { "name": "head", "tip": "head", "does": "looks", "when": [ { "fact": "Nonsense", "compare": "gt", "value": 0 } ] } ])"));
    (void)scene.Ground(-0.2f);
    const EntityId someone = scene.Walker();
    scene.RunTicks(2);
    ASSERT_EQ(Said(scene.Goals().Look(Walkers::By(1), someone, std::nullopt, Vec3d(-3.0f, 1.55f, -3.0f))),
              LimbGoalRefusal::None);
    scene.RunTicks(kSettled);
    EXPECT_NEAR(scene.Sole(someone, kFootL).Y, -0.2f, 2.0e-3f);
    ExpectNear(scene.Facing(someone, kHeadJoint), Vec3d::Forward(), 1.0e-3f);
    scene.Lunge(someone);
    scene.RunTicks(kSettled);
    EXPECT_NEAR(scene.Sole(someone, kFootL).Y, 0.0f, 2.0e-3f);
}

// A blend starts from what the layers posed: a goal that went into it would be added on top of itself.
TEST(PoseGoals, ABlendDoesNotStartFromAGoal)
{
    const auto headDuringALunge = [](bool looks) {
        Walkers scene;
        (void)scene.Ground();
        const EntityId someone = scene.Walker();
        scene.RunTicks(2);
        if (looks)
        {
            EXPECT_EQ(Said(scene.Goals().Look(Walkers::By(1), someone, std::nullopt, Vec3d(-3.0f, 1.55f, -3.0f))),
                      LimbGoalRefusal::None);
        }
        scene.RunTicks(kSettled * 2);
        // The blend's own offset is of the chest, which the look turned.
        scene.Lunge(someone);
        std::vector<Vec3d> chest;
        for (int tick = 0; tick < 8; ++tick)
        {
            scene.RunTicks(1);
            chest.push_back(scene.PlaceOf(someone, kChestJoint));
            const AnimPosePool::Slot& slot = scene.SlotOf(someone);
            EXPECT_LT(slot.Offsets[kHeadJoint].Angle, 1.0e-4f);
            EXPECT_LT(slot.Offsets[kChestJoint].Angle, 1.0e-4f);
        }
        return chest;
    };
    const std::vector<Vec3d> plain = headDuringALunge(false);
    const std::vector<Vec3d> looking = headDuringALunge(true);
    for (std::size_t tick = 0; tick < plain.size(); ++tick)
        ExpectNear(looking[tick], plain[tick], 1.0e-4f);
}

TEST(PoseGoals, WorkersGiveTheSamePose)
{
    const auto run = [](std::uint32_t workers) {
        Walkers scene(workers);
        (void)scene.Ground(0.0f, Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(8.0f)));
        std::vector<EntityId> crowd;
        for (int i = 0; i < 40; ++i)
            crowd.push_back(scene.Walker(Vec3d(static_cast<float>(i % 8), 0.0f, static_cast<float>(i / 8) * 0.2f)));
        scene.RunTicks(2);
        for (std::size_t i = 0; i < crowd.size(); ++i)
            EXPECT_EQ(Said(scene.Goals().Look(Walkers::By(i + 1), crowd[i], crowd[(i + 7) % crowd.size()])),
                      LimbGoalRefusal::None);
        scene.RunTicks(20);
        std::vector<std::vector<Transform3f>> poses;
        for (const EntityId someone : crowd)
            poses.push_back(scene.PoseOf(someone));
        return poses;
    };
    const auto serial = run(0);
    const auto parallel = run(4);
    for (std::size_t i = 0; i < serial.size(); ++i)
        EXPECT_TRUE(SamePose(serial[i], parallel[i])) << i;
}

// Moved with everything it stands on and looks at, as by a link with the same room on both sides, its pose does not
// change at all.
TEST(PoseGoals, ACrossingLeavesThePoseAsItWas)
{
    const Transform3f through{ Vec3d(40.0f, 3.0f, 8.0f), Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f)), Vec3d::One() };
    Walkers scene;
    (void)scene.Block(Vec3d(0.0f, -0.2f, 0.0f), Vec3d(5.0f, 0.5f, 5.0f));
    (void)scene.Block(through.TransformPoint(Vec3d(0.0f, -0.2f, 0.0f)), Vec3d(5.0f, 0.5f, 5.0f));
    const EntityId someone = scene.Walker();
    const EntityId watched = scene.Place(Vec3d(-3.0f, 1.55f, -3.0f));
    scene.RunTicks(2);
    ASSERT_EQ(Said(scene.Goals().Look(Walkers::By(1), someone, watched)), LimbGoalRefusal::None);
    scene.RunTicks(kSettled * 2);
    const std::vector<Transform3f> before = scene.PoseOf(someone);
    ASSERT_NEAR(before[kHips].Position.Y, 0.7f, 2.0e-3f);
    for (const EntityId entity : { someone, watched })
        ASSERT_EQ(RelocateEntity(scene.Entities, entity, { .Mapping = through }).Outcome, RelocationOutcome::Relocated);
    for (int tick = 0; tick < 3; ++tick)
    {
        scene.RunTicks(1);
        // Only the mover's next step knows what it stands on again.
        scene.Entities.TryGet<SupportState>(someone)->Kind = SupportKind::Stable;
        const std::vector<Transform3f> after = scene.PoseOf(someone);
        for (std::size_t joint = 0; joint < before.size(); ++joint)
        {
            ExpectNear(after[joint].Position, before[joint].Position, 1.0e-3f);
            EXPECT_GT(std::abs(after[joint].Rotation.Dot(before[joint].Rotation)), 1.0f - 1.0e-5f);
        }
    }
}

TEST(PoseGoals, AnAnatomyWithNoLimbsHasNoStateAndKeepsItsPoseToTheBit)
{
    Walkers without(0, WalkerAnatomy("[]"));
    (void)without.Ground(-0.2f);
    const EntityId someone = without.Walker();
    without.RunTicks(5);
    EXPECT_EQ(without.Limbs(someone), nullptr);
    EXPECT_FLOAT_EQ(without.PlaceOf(someone, kHips).Y, 0.9f);
}

TEST(PoseGoals, OneThatIsStoppedDoesNotEase)
{
    Walkers scene;
    (void)scene.Ground();
    const EntityId someone = scene.Walker();
    scene.RunTicks(2);
    ASSERT_EQ(Said(scene.Goals().Look(Walkers::By(1), someone, std::nullopt, Vec3d(-3.0f, 1.55f, -3.0f))),
              LimbGoalRefusal::None);
    scene.RunTicks(4);
    ActorTimeLeases stopped;
    ASSERT_TRUE(AcquireActorTimeLease(stopped, Walkers::By(2).Owner, 0, scene.Now));
    scene.Entities.AddComponent(someone, stopped);
    if (!scene.Entities.HasComponent<ActorTime>(someone))
        scene.Entities.AddComponent(someone, ActorTime{});
    scene.RunTicks(1); // a lease holds from the tick after it is taken
    const float turned = scene.Facing(someone, kHeadJoint).X;
    ASSERT_LT(turned, -0.05f);
    scene.RunTicks(10);
    EXPECT_NEAR(scene.Facing(someone, kHeadJoint).X, turned, 1.0e-4f);
}

TEST(PoseGoals, ASocketOfARigWithNoAnatomyIsReached)
{
    Walkers scene;
    (void)scene.Ground();
    const EntityId someone = scene.Walker();
    const DataAssetHandle plain = scene.Load("asset://figure/plain.rig.sdata", kAnimRigType,
                                             R"({ "sockets": [ { "name": "grip", "joint": "hand" } ],)"
                                                 + Walkers::RigJson(false).substr(1));
    ASSERT_TRUE(scene.Bound(plain).Valid) << scene.Describe(scene.Bound(plain));
    const EntityId held = scene.Place(Vec3d(0.0f, 0.2f, -0.3f));
    scene.Animate(held, plain);
    scene.RunTicks(2);
    EXPECT_EQ(Said(scene.Goals().Reach(Walkers::By(1, LeaseStep::Update), someone, "arm", held, "grip")),
              LimbGoalRefusal::NotHeld);
    EXPECT_FALSE(scene.Entities.HasComponent<AnimSimulatedPoseConsumer>(held)) << "a refused reach has nothing posed";
    ASSERT_EQ(Said(scene.Goals().Reach(Walkers::By(1), someone, "arm", held, "grip")), LimbGoalRefusal::None);
    EXPECT_TRUE(scene.Entities.HasComponent<AnimSimulatedPoseConsumer>(held));
    scene.RunTicks(kSettled * 2);
    ExpectNear(scene.PlaceOf(someone, kHand), scene.PlaceOf(held, kHand), 2.0e-3f);
}

// As a host without physics registers it.
TEST(PoseGoals, WithoutPhysicsAHeadStillLooksAndFeetKeepTheClip)
{
    Walkers scene(0, WalkerAnatomy(), false, WalkerSkeleton(), false);
    (void)scene.Ground(-0.2f);
    const EntityId someone = scene.Walker();
    scene.RunTicks(2);
    ASSERT_EQ(Said(scene.Goals().Look(Walkers::By(1), someone, std::nullopt, Vec3d(-3.0f, 1.55f, -3.0f))),
              LimbGoalRefusal::None);
    scene.RunTicks(kSettled * 2);
    EXPECT_LT(scene.Facing(someone, kHeadJoint).X, -0.5f);
    EXPECT_NEAR(scene.Sole(someone, kFootL).Y, 0.0f, 1.0e-3f);
}

// Turning cannot pose a joint that is bound mirrored or stretched one way.
TEST(PoseGoals, ALimbOfAJointThatTurningCannotPoseIsLeftOut)
{
    SkeletonData skeleton = WalkerSkeleton();
    skeleton.Joints[kThighL].BindScale = Vec3d(-1.0f, 1.0f, 1.0f);
    skeleton.Joints[kForearm].BindScale = Vec3d(1.0f, 2.0f, 1.0f);
    Walkers scene(0, WalkerAnatomy(), false, std::move(skeleton));
    const AnatomyBinding* bound = scene.Entities.GetResource<AnatomyBindings>().Resolve(
        scene.Bound(scene.Rig).Anatomy, scene.Bound(scene.Rig).Skeleton, scene.Entities);
    ASSERT_NE(bound, nullptr);
    std::vector<std::string> limbs;
    for (const AnatomyBoundLimb& limb : bound->Limbs)
        limbs.push_back(limb.Name);
    std::ranges::sort(limbs);
    EXPECT_EQ(limbs, (std::vector<std::string>{ "head", "leg_r" }));
    for (const char* lost : { "leg_l", "arm" })
        EXPECT_TRUE(std::ranges::any_of(bound->Diagnostics, [&](const AnimDiagnostic& said) {
            return said.Code == "anatomy.limb_unbound" && said.Message.find(lost) != std::string::npos
                && said.Message.find("mirrored or scaled unevenly") != std::string::npos;
        })) << lost;
}
