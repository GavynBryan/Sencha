// A PhysicsJoint and the ends it names: docs/physics/rigid-bodies.md, "Authored joints".

#include "AuthoredJointScene.h"
#include "BodyTrace.h"
#include "ContactScene.h"

#include <core/hash/Fnv1a.h>
#include <physics/PhysicsRegistration.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <ostream>

namespace
{
using Scene = AuthoredJointScene;

const Quatf kUpToForward = Quatf::FromAxisAngle(Vec3d::Right(), std::numbers::pi_v<float> * 0.5f);

float Apart(const Vec3d& a, const Vec3d& b)
{
    return (a - b).Magnitude();
}

// A crate four metres up, held at a point a metre above its centre by the world or by a
// static block beside that point.
struct HangingKind
{
    const char* Name;
    PhysicsJoint Joint;
    Quatf Turn = Quatf::Identity();
    float Drops = 0.0f;
};

std::ostream& operator<<(std::ostream& out, const HangingKind& kind)
{
    return out << kind.Name;
}

const HangingKind kHangingKinds[] = {
    { "Fixed", { .Kind = JointKind::Fixed } },
    { "Ball", { .Kind = JointKind::Ball } },
    { "Hinge", { .Kind = JointKind::Hinge }, kUpToForward },
    { "Slider", { .Kind = JointKind::Slider, .MinPosition = -1.0f, .MaxPosition = 0.0f }, Quatf::Identity(), 1.0f },
    { "SwingTwist", { .Kind = JointKind::SwingTwist } },
};

class HangingJoint : public ::testing::TestWithParam<HangingKind>
{
};
} // namespace

TEST_P(HangingJoint, HoldsFromTheWorldAndFromABody)
{
    for (const bool fromWorld : { true, false })
    {
        SCOPED_TRACE(fromWorld ? "from the world" : "from a body");
        Scene scene;
        const EntityId crate = scene.Crate(Vec3d(0.0f, 4.0f, 0.0f));
        const EntityId block =
            scene.Solid(Scene::At(Vec3d(0.0f, 6.0f, 0.0f)), Vec3d(0.5f, 0.5f, 0.5f), std::nullopt);
        PhysicsJoint joint = GetParam().Joint;
        joint.A = fromWorld ? PersistableRef{} : scene.Named(block);
        joint.B = scene.Named(crate);
        const EntityId entity = scene.Join(joint, Scene::At(Vec3d(0.0f, 5.0f, 0.0f), GetParam().Turn));
        scene.Tick(120);
        ASSERT_TRUE(scene.IsMade(entity));
        EXPECT_LT(Apart(scene.PointOf(crate, Vec3d::Up()), Vec3d(0.0f, 5.0f - GetParam().Drops, 0.0f)), 0.03f);
    }
}

INSTANTIATE_TEST_SUITE_P(Joints, HangingJoint, ::testing::ValuesIn(kHangingKinds),
                         [](const auto& kind) { return std::string(kind.param.Name); });

TEST(AuthoredJoint, ARopeAsPlacedHoldsItsTwoPointsApartAsTheyWere)
{
    Scene scene;
    const EntityId crate = scene.Crate(Vec3d(1.5f, 4.0f, 0.0f));
    const PhysicsJoint rope{ .Kind = JointKind::Distance, .B = scene.Named(crate), .OffsetB = Vec3d(0.0f, 0.5f, 0.0f) };
    const Vec3d hook(0.0f, 6.0f, 0.0f);
    const EntityId joint = scene.Join(rope, Scene::At(hook));
    const float placed = Apart(hook, Vec3d(1.5f, 4.5f, 0.0f));
    float lowest = 10.0f;
    for (int tick = 0; tick < 120; ++tick)
    {
        scene.Tick();
        EXPECT_NEAR(Apart(scene.PointOf(crate, rope.OffsetB), hook), placed, 0.03f);
        lowest = std::min(lowest, scene.PoseOf(crate).Position.Y);
    }
    EXPECT_LT(lowest, 3.7f) << "a pendulum swings down";
    EXPECT_TRUE(scene.IsMade(joint));
}

TEST(AuthoredJoint, ARopeWithASmallShortestGoesSlack)
{
    Scene scene;
    const EntityId crate = scene.Crate(Vec3d(0.0f, 5.0f, 0.0f));
    (void)scene.Join({ .Kind = JointKind::Distance, .B = scene.Named(crate), .MinDistance = 0.01f, .MaxDistance = 3.0f },
                     Scene::At(Vec3d(0.0f, 6.0f, 0.0f)));
    scene.Tick(240);
    EXPECT_NEAR(scene.PoseOf(crate).Position.Y, 3.0f, 0.1f) << "it falls until the rope is taut";
}

TEST(AuthoredJoint, APulleyLiftsOneEndAsTheOtherGoesDown)
{
    Scene scene;
    const EntityId bucket = scene.Crate(Vec3d(0.0f, 2.0f, 0.0f));
    const EntityId weight = scene.Crate(Vec3d(2.0f, 4.0f, 0.0f));
    scene.Entities().TryGet<RigidBody>(weight)->Mass = 3.0f;
    const EntityId joint = scene.Join(
        { .Kind = JointKind::Pulley, .A = scene.Named(bucket), .B = scene.Named(weight), .SecondWheel = Vec3d(2.0f, 0.0f, 0.0f) },
        Scene::At(Vec3d(0.0f, 6.0f, 0.0f)));
    scene.Tick(30);
    ASSERT_TRUE(scene.IsMade(joint));
    const float up = scene.PoseOf(bucket).Position.Y;
    const float down = scene.PoseOf(weight).Position.Y;
    EXPECT_GT(up, 2.3f);
    EXPECT_NEAR((6.0f - up) + (6.0f - down), 6.0f, 0.05f) << "the rope keeps the length it was placed with";
}

TEST(AuthoredJoint, AnEndThatIsNotHereIsWaitedForAndIsNeverTheWorld)
{
    Scene scene;
    const EntityId crate = scene.Crate(Vec3d(0.0f, 4.0f, 0.0f));
    const PersistableRef missing{ {}, PersistentEntityId{ 0x999 } };
    const EntityId waiting =
        scene.Join({ .Kind = JointKind::Fixed, .A = missing, .B = scene.Named(crate) }, Scene::At(Vec3d(0.0f, 4.0f, 0.0f)));
    scene.Tick(30);
    EXPECT_FALSE(scene.IsMade(waiting));
    EXPECT_LT(scene.PoseOf(crate).Position.Y, 3.5f) << "nothing holds the crate while the joint waits";

    const EntityId held = scene.Crate(Vec3d(5.0f, 4.0f, 0.0f));
    const EntityId toWorld =
        scene.Join({ .Kind = JointKind::Fixed, .B = scene.Named(held) }, Scene::At(Vec3d(5.0f, 4.0f, 0.0f)));
    scene.Tick(30);
    EXPECT_TRUE(scene.IsMade(toWorld));
    EXPECT_NEAR(scene.PoseOf(held).Position.Y, 4.0f, 0.01f);
    EXPECT_EQ(scene.Lines.Errors().size(), 0u) << "waiting is no fault";
}

TEST(AuthoredJoint, AnEndWithNoBodyYetIsWaitedFor)
{
    Scene scene;
    const EntityId crate = scene.Crate(Vec3d(0.0f, 4.0f, 0.0f));
    const EntityId hook = scene.Place(Scene::At(Vec3d(0.0f, 6.0f, 0.0f)));
    const EntityId joint = scene.Join({ .Kind = JointKind::Fixed, .A = scene.Named(hook), .B = scene.Named(crate) },
                                      Scene::At(Vec3d(0.0f, 5.0f, 0.0f)));
    scene.Tick(5);
    EXPECT_FALSE(scene.IsMade(joint));

    scene.Entities().AddComponent<Collider>(hook, Collider{ CollisionShape::MakeBox(Vec3d(0.1f, 0.1f, 0.1f)) });
    scene.Tick();
    EXPECT_TRUE(scene.IsMade(joint));
}

TEST(AuthoredJoint, AnAngleIsMeasuredFromWhereTheDoorWasPlacedThoughTheFrameComesLater)
{
    Scene scene;
    const EntityId door =
        scene.Solid(Scene::At(Vec3d(0.5f, 1.0f, 0.0f)), Vec3d(0.5f, 1.0f, 0.05f), BodyMotion::Dynamic);
    scene.Entities().TryGet<RigidBody>(door)->GravityScale = 0.0f;
    const EntityId frame = scene.Solid(Scene::At(Vec3d(-0.5f, 1.0f, 0.0f)), Vec3d(0.5f, 1.0f, 0.1f), std::nullopt,
                                       Scene::kNextRoom);
    scene.Sleep(Scene::kNextRoom);
    const EntityId joint = scene.Join({ .A = scene.Named(frame), .B = scene.Named(door) },
                                      Scene::At(Vec3d(0.0f, 1.0f, 0.0f)));
    scene.Tick();
    ASSERT_FALSE(scene.IsMade(joint));
    const Quatf turn = Quatf::FromAxisAngle(Vec3d::Up(), 0.5f);
    scene.Simulation().SetBodyTransform(scene.BodyOf(door),
                                        Vec3d(0.0f, 1.0f, 0.0f) + turn.RotateVector(Vec3d(0.5f, 0.0f, 0.0f)), turn);

    scene.Wake(Scene::kNextRoom);
    scene.Tick();
    ASSERT_TRUE(scene.IsMade(joint));
    EXPECT_NEAR(scene.PositionOf(joint), 0.5f, 0.01f);
}

TEST(AuthoredJoint, AHalfOpenDoorReadsTheSameAngleWhenItsZoneReturns)
{
    Scene scene;
    const HungDoor door(scene, DrivenTo(0.8f), Scene::kHere, Scene::kNextRoom);
    scene.Tick(120);
    ASSERT_NEAR(scene.PositionOf(door.Joint), 0.8f, 0.02f);

    scene.Sleep(Scene::kNextRoom);
    scene.Tick(5);
    EXPECT_FALSE(scene.IsMade(door.Joint));
    EXPECT_EQ(scene.Simulation().ConstraintCount(), 0u);

    scene.Wake(Scene::kNextRoom);
    scene.Tick();
    ASSERT_TRUE(scene.IsMade(door.Joint));
    EXPECT_NEAR(scene.PositionOf(door.Joint), 0.8f, 0.02f);
    EXPECT_TRUE(scene.Simulation().IsPairExcluded(scene.BodyOf(door.Frame), scene.BodyOf(door.Door)));
}

TEST(AuthoredJoint, AJointLeavesAndReturnsWithItsOwnZone)
{
    Scene scene;
    const EntityId crate = scene.Crate(Vec3d(0.0f, 4.0f, 0.0f));
    const EntityId joint = scene.Join({ .Kind = JointKind::Fixed, .B = scene.Named(crate) },
                                      Scene::At(Vec3d(0.0f, 4.0f, 0.0f)), Scene::kNextRoom);
    scene.Tick(2);
    ASSERT_TRUE(scene.IsMade(joint));
    scene.Sleep(Scene::kNextRoom);
    scene.Tick(30);
    EXPECT_LT(scene.PoseOf(crate).Position.Y, 3.5f);
    scene.Wake(Scene::kNextRoom);
    scene.Tick(2);
    EXPECT_TRUE(scene.IsMade(joint));
}

TEST(AuthoredJoint, ABodyBuiltAgainIsJoinedAgain)
{
    Scene scene;
    const HungDoor door(scene, DrivenTo(0.5f));
    scene.Tick(120);
    const PhysicsBodyId before = scene.BodyOf(door.Door);
    const Collider collider = *scene.Reader().TryGet<Collider>(door.Door);
    scene.Entities().RemoveComponent<Collider>(door.Door);
    scene.Tick();
    ASSERT_FALSE(scene.IsMade(door.Joint));
    scene.Entities().AddComponent<Collider>(door.Door, collider);
    scene.Tick();
    ASSERT_NE(scene.BodyOf(door.Door), before);
    EXPECT_TRUE(scene.IsMade(door.Joint));
    EXPECT_NEAR(scene.PositionOf(door.Joint), 0.5f, 0.02f);
}

TEST(AuthoredJoint, TakingTheJointAwayLetsGoAndTheEndsMeetAgain)
{
    for (const bool destroyed : { true, false })
    {
        Scene scene;
        const HungDoor door(scene);
        scene.Tick(2);
        ASSERT_EQ(scene.Simulation().ConstraintCount(), 1u);
        if (destroyed)
            scene.Entities().DestroyEntity(door.Joint);
        else
            scene.Entities().RemoveComponent<PhysicsJoint>(door.Joint);
        scene.Tick();
        EXPECT_EQ(scene.Simulation().ConstraintCount(), 0u);
        EXPECT_FALSE(scene.Simulation().IsPairExcluded(scene.BodyOf(door.Frame), scene.BodyOf(door.Door)));
    }
}

TEST(AuthoredJoint, TwoJointsOnOnePairKeepItApartUntilBothAreGone)
{
    Scene scene;
    const EntityId below = scene.Crate(Vec3d(0.0f, 4.0f, 0.0f));
    const EntityId above = scene.Crate(Vec3d(0.0f, 4.8f, 0.0f));
    const PhysicsJoint ball{ .Kind = JointKind::Ball, .A = scene.Named(below), .B = scene.Named(above) };
    const EntityId first = scene.Join(ball, Scene::At(Vec3d(0.3f, 4.4f, 0.0f)));
    const EntityId second = scene.Join(ball, Scene::At(Vec3d(-0.3f, 4.4f, 0.0f)));
    const auto excluded = [&] { return scene.Simulation().IsPairExcluded(scene.BodyOf(below), scene.BodyOf(above)); };
    scene.Tick();
    ASSERT_TRUE(excluded());
    scene.Entities().DestroyEntity(first);
    scene.Tick();
    EXPECT_TRUE(excluded()) << "the second joint still holds them apart";
    scene.Edit(second).EndsCollide = true;
    scene.Tick();
    EXPECT_TRUE(scene.IsMade(second));
    EXPECT_FALSE(excluded());
}

TEST(AuthoredJoint, AGamesOwnExclusionOutlivesTheJoints)
{
    Scene scene;
    const HungDoor door(scene);
    scene.Tick();
    const PhysicsBodyId frame = scene.BodyOf(door.Frame);
    const PhysicsBodyId leaf = scene.BodyOf(door.Door);
    scene.Simulation().ExcludePair(frame, leaf);
    scene.Entities().DestroyEntity(door.Joint);
    scene.Tick();
    EXPECT_TRUE(scene.Simulation().IsPairExcluded(frame, leaf));
    scene.Simulation().IncludePair(frame, leaf);
    EXPECT_FALSE(scene.Simulation().IsPairExcluded(frame, leaf));
}

TEST(AuthoredJoint, ABrokenJointSaysSoOnceAndStaysBrokenUntilItIsMended)
{
    Scene scene;
    const EntityId crate = scene.Crate(Vec3d(0.0f, 4.0f, 0.0f));
    const EntityId joint = scene.Join({ .Kind = JointKind::Fixed, .B = scene.Named(crate), .BreakForce = 5.0f },
                                      Scene::At(Vec3d(0.0f, 5.0f, 0.0f)));
    int reports = 0;
    for (int tick = 0; tick < 60; ++tick)
    {
        scene.Tick();
        reports += static_cast<int>(scene.Joints().Broken().size());
    }
    EXPECT_EQ(reports, 1);
    EXPECT_TRUE(scene.Kept(joint).Broken);
    EXPECT_FALSE(scene.IsMade(joint));
    EXPECT_LT(scene.PoseOf(crate).Position.Y, 3.0f);

    scene.Edit(joint).BreakForce = 0.0f;
    scene.Tick();
    EXPECT_FALSE(scene.IsMade(joint)) << "another edit does not mend it";

    scene.Edit(joint).Broken = false;
    scene.Tick();
    EXPECT_TRUE(scene.IsMade(joint));
}

TEST(AuthoredJoint, TheMotorFollowsTheComponentWithoutMakingTheJointAgain)
{
    Scene scene;
    const HungDoor door(scene, DrivenTo(0.4f));
    scene.Tick(120);
    ASSERT_NEAR(scene.PositionOf(door.Joint), 0.4f, 0.02f);
    const PhysicsConstraintId before = scene.Joints().ConstraintOf(door.Joint);
    scene.Edit(door.Joint).MotorTarget = 1.2f;
    scene.Tick(120);
    EXPECT_NEAR(scene.PositionOf(door.Joint), 1.2f, 0.02f);
    EXPECT_EQ(scene.Joints().ConstraintOf(door.Joint), before);
}

TEST(AuthoredJoint, AnEditMakesItAgainAtTheSameAngle)
{
    Scene scene;
    const HungDoor door(scene, DrivenTo(0.4f));
    scene.Tick(120);
    const PhysicsConstraintId before = scene.Joints().ConstraintOf(door.Joint);
    scene.Edit(door.Joint).MaxAngle = 1.0f;
    scene.Tick();
    EXPECT_NE(scene.Joints().ConstraintOf(door.Joint), before);
    EXPECT_EQ(scene.Simulation().ConstraintCount(), 1u);
    EXPECT_NEAR(scene.PositionOf(door.Joint), 0.4f, 0.02f);
}

TEST(AuthoredJoint, NothingIsLookedAtWhileNothingChanges)
{
    Scene scene;
    const HungDoor door(scene, DrivenTo(0.4f));
    scene.Tick(5);
    const std::uint64_t before = scene.Joints().Examined();
    scene.Tick(30);
    EXPECT_EQ(scene.Joints().Examined(), before);
}

TEST(AuthoredJoint, WhatMeansNothingIsSaidOnceAndNotMade)
{
    Scene scene;
    const EntityId crate = scene.Crate(Vec3d(0.0f, 4.0f, 0.0f));
    const EntityId wall = scene.Solid(Scene::At(Vec3d(5.0f, 4.0f, 0.0f)), Vec3d(1.0f, 1.0f, 1.0f), std::nullopt);
    const PersistableRef crateRef = scene.Named(crate);
    const EntityId limits = scene.Join({ .B = crateRef, .MinAngle = 0.5f }, Scene::At(Vec3d(0.0f, 5.0f, 0.0f)));
    const EntityId self = scene.Join({ .A = crateRef, .B = crateRef }, Scene::At(Vec3d(0.0f, 5.0f, 0.0f)));
    const EntityId still = scene.Join({ .B = scene.Named(wall) }, Scene::At(Vec3d(5.0f, 5.0f, 0.0f)));
    for (int tick = 0; tick < 20; ++tick)
    {
        scene.Edit(limits).EndsCollide = !scene.Edit(limits).EndsCollide;
        scene.Tick();
    }
    EXPECT_EQ(scene.Joints().FaultOf(limits), JointFault::LimitsMissZero);
    EXPECT_EQ(scene.Joints().FaultOf(self), JointFault::Ends);
    EXPECT_EQ(scene.Joints().FaultOf(still), JointFault::Ends);
    EXPECT_EQ(scene.Simulation().ConstraintCount(), 0u);
    EXPECT_EQ(scene.Lines.Errors().size(), 3u);

    scene.Edit(limits).MinAngle = -0.5f;
    scene.Tick();
    EXPECT_TRUE(scene.IsMade(limits));
}

TEST(AuthoredJoint, AScaledAndAParentedEndAreTiedWhereTheyStand)
{
    Scene scene;
    // Twice as wide, so a point half a metre along its space is a metre away.
    const EntityId crate = scene.Solid(Scene::At(Vec3d(0.0f, 4.0f, 0.0f), Quatf::Identity(), Vec3d(2.0f, 1.0f, 1.0f)),
                                       Vec3d(0.5f, 0.5f, 0.5f), BodyMotion::Dynamic);
    const EntityId cart = scene.Place(Scene::At(Vec3d(1.0f, 6.0f, 0.0f), kUpToForward));
    const PhysicsJoint rope{ .Kind = JointKind::Distance, .B = scene.Named(crate), .OffsetB = Vec3d(0.5f, 0.0f, 0.0f) };
    const EntityId joint = scene.Join(rope, Scene::At(Vec3d::Zero()));
    scene.Entities().AddComponent<Parent>(joint, Parent{ cart });
    scene.Tick(120);
    ASSERT_TRUE(scene.IsMade(joint));
    EXPECT_NEAR(Apart(scene.PointOf(crate, Vec3d(1.0f, 0.0f, 0.0f)), Vec3d(1.0f, 6.0f, 0.0f)), 2.0f, 0.03f);
}

TEST(AuthoredJoint, AChainMovesTheSameWhereverItsJointsAreStored)
{
    const auto trace = [](bool storedElsewhere) {
        Scene scene;
        std::array<EntityId, 4> links;
        for (std::size_t index = 0; index < links.size(); ++index)
            links[index] = scene.Crate(Vec3d(1.2f * static_cast<float>(index + 1), 6.0f, 0.0f));
        std::array<EntityId, 4> joints;
        for (std::size_t index = 0; index < links.size(); ++index)
            joints[index] = scene.Join({ .Kind = JointKind::Ball,
                                         .A = index == 0 ? PersistableRef{} : scene.Named(links[index - 1]),
                                         .B = scene.Named(links[index]) },
                                       Scene::At(Vec3d(1.2f * static_cast<float>(index) + 0.6f, 6.0f, 0.0f)));
        if (storedElsewhere)
            for (const std::size_t index : { std::size_t{ 2 }, std::size_t{ 0 } })
                scene.Entities().AddComponent<RelocationSerial>(joints[index], {});
        std::uint64_t hash = kFnv1aOffsetBasis;
        for (int tick = 0; tick < 120; ++tick)
        {
            scene.Tick();
            const std::array ids{ scene.BodyOf(links[0]), scene.BodyOf(links[1]), scene.BodyOf(links[2]),
                                  scene.BodyOf(links[3]) };
            HashBodies(hash, scene.Simulation(), ids);
        }
        return hash;
    };
    const std::uint64_t once = trace(false);
    EXPECT_EQ(trace(false), once);
    EXPECT_EQ(trace(true), once);
}

namespace
{
const Transform3f kThroughPortal{ Vec3d(20.0f, 0.0f, 0.0f),
                                  Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float> * 0.5f), Vec3d::One() };

struct PortalScene : Scene
{
    PortalScene()
    {
        InstallPhysicsBackendRelocation(Entities(), Simulation(), Step.GetCharacterMovers());
    }
    void Cross(EntityId entity)
    {
        ASSERT_EQ(RelocateEntity(Entities(), entity, RigidRelocation{ .Mapping = kThroughPortal }).Outcome,
                  RelocationOutcome::Relocated);
    }
};
} // namespace

TEST(AuthoredJoint, AnEndThatGoesThroughAPortalAloneBreaksTheJoint)
{
    for (const JointKind kind : { JointKind::Ball, JointKind::Distance, JointKind::Pulley })
    {
        PortalScene scene;
        const EntityId crate = scene.Crate(Vec3d(0.0f, 4.0f, 0.0f));
        const EntityId other = scene.Crate(Vec3d(2.0f, 4.0f, 0.0f));
        const EntityId joint =
            scene.Join({ .Kind = kind, .A = scene.Named(crate), .B = scene.Named(other) }, Scene::At(Vec3d(1.0f, 6.0f, 0.0f)));
        scene.Tick(2);
        ASSERT_TRUE(scene.IsMade(joint));
        scene.Cross(crate);
        const float there = scene.PoseOf(crate).Position.X;
        scene.Tick();
        EXPECT_TRUE(scene.Kept(joint).Broken);
        EXPECT_FALSE(scene.IsMade(joint));
        EXPECT_EQ(scene.Joints().Broken().size(), 1u);
        EXPECT_NEAR(scene.PoseOf(crate).Position.X, there, 0.1f) << "nothing drags it back";
    }
}

TEST(AuthoredJoint, EndsThatGoThroughTogetherStayJoined)
{
    PortalScene scene;
    const EntityId above = scene.Crate(Vec3d(0.0f, 6.0f, 0.0f));
    const EntityId below = scene.Crate(Vec3d(0.0f, 4.0f, 0.0f));
    scene.Entities().AddComponent<Parent>(below, Parent{ above });
    scene.Entities().TryGet<LocalTransform>(below)->Value.Position = Vec3d(0.0f, -2.0f, 0.0f);
    const EntityId joint = scene.Join({ .Kind = JointKind::Ball, .A = scene.Named(above), .B = scene.Named(below) },
                                      Scene::At(Vec3d(0.0f, 5.0f, 0.0f)));
    scene.Tick(2);
    ASSERT_TRUE(scene.IsMade(joint));
    scene.Cross(above);
    scene.Tick(10);
    EXPECT_TRUE(scene.IsMade(joint));
    EXPECT_LT(Apart(scene.PointOf(above, Vec3d(0.0f, -1.0f, 0.0f)), scene.PointOf(below, Vec3d::Up())), 0.03f);
}
