// joint.set_motor, joint.motor_hold, joint.position and joint.broken, through the catalog a level binds.

#include "AuthoredJointScene.h"

#include <authored/AuthoredApi.h>
#include <physics/JointVerbs.h>

#include <gtest/gtest.h>

namespace
{
using Scene = AuthoredJointScene;

VerbInvocation HeldBy(EntityId holder, std::uint64_t key = 1)
{
    VerbInvocation invocation;
    invocation.Owner = { holder, key };
    return invocation;
}
} // namespace

TEST(JointVerbs, AMotorDrivesADoorByDegrees)
{
    Scene scene;
    const HungDoor door(scene);
    scene.Tick();
    JointOperations joints(scene.Entities(), scene.Joints());
    EXPECT_TRUE(joints.SetMotor(door.Joint, JointMotorMode::Position, 60.0f, 40.0f).Answer().Accepted());
    scene.Tick(180);
    ASSERT_TRUE(joints.Position(door.Joint).has_value());
    EXPECT_NEAR(*joints.Position(door.Joint), 60.0f, 1.5f);

    EXPECT_TRUE(joints.SetMotor(door.Joint, JointMotorMode::Position, 0.0f).Answer().Accepted());
    EXPECT_FLOAT_EQ(scene.Kept(door.Joint).MotorMaxForce, 40.0f) << "a strength left out stays";
    scene.Tick(180);
    EXPECT_NEAR(*joints.Position(door.Joint), 0.0f, 1.5f);
}

TEST(JointVerbs, AMotorDrivesASliderByMetres)
{
    Scene scene;
    const EntityId lift = scene.Crate(Vec3d(0.0f, 2.0f, 0.0f));
    const EntityId joint = scene.Join({ .Kind = JointKind::Slider, .B = scene.Named(lift), .MaxPosition = 3.0f },
                                      Scene::At(Vec3d(0.0f, 2.0f, 0.0f)));
    scene.Tick();
    JointOperations joints(scene.Entities(), scene.Joints());
    EXPECT_TRUE(joints.SetMotor(joint, JointMotorMode::Position, 2.0f).Answer().Accepted());
    scene.Tick(240);
    EXPECT_NEAR(*joints.Position(joint), 2.0f, 0.05f);
    EXPECT_NEAR(scene.PoseOf(lift).Position.Y, 4.0f, 0.05f);
}

TEST(JointVerbs, WhatHasNoMotorRefusesAndWhatIsNotMadeHasNoPosition)
{
    Scene scene;
    const EntityId crate = scene.Crate(Vec3d(0.0f, 4.0f, 0.0f));
    const EntityId ball = scene.Join({ .Kind = JointKind::Ball, .B = scene.Named(crate) }, Scene::At(Vec3d(0.0f, 5.0f, 0.0f)));
    const HungDoor door(scene);
    JointOperations joints(scene.Entities(), scene.Joints());
    EXPECT_FALSE(joints.Position(door.Joint).has_value()) << "nothing has stepped yet";
    scene.Tick();
    const auto refused = [&](EntityId joint, float strength, JointMotorRefusal reason) {
        const VerbAnswer answer = joints.SetMotor(joint, JointMotorMode::Velocity, 1.0f, strength).Answer();
        return answer.Status == VerbAdmission::Refused && answer.Detail == static_cast<std::uint16_t>(reason);
    };
    EXPECT_TRUE(refused(ball, 0.0f, JointMotorRefusal::NoMotor));
    EXPECT_TRUE(refused(crate, 0.0f, JointMotorRefusal::NoMotor));
    const PhysicsJoint before = scene.Kept(door.Joint);
    EXPECT_TRUE(refused(door.Joint, -5.0f, JointMotorRefusal::OutOfRange));
    EXPECT_EQ(scene.Kept(door.Joint), before);
    EXPECT_FALSE(joints.Position(ball).has_value());
}

TEST(JointVerbs, ReadingAJointWhoseComponentWasTakenAwayBeforeTheSyncAnswersNothing)
{
    Scene scene;
    const HungDoor door(scene, DrivenTo(0.4f));
    scene.Tick(60);
    JointOperations joints(scene.Entities(), scene.Joints());
    ASSERT_TRUE(joints.Position(door.Joint).has_value());

    scene.Entities().RemoveComponent<PhysicsJoint>(door.Joint);
    EXPECT_FALSE(joints.Position(door.Joint).has_value()) << "the binding still holds the joint until its sync";
    EXPECT_FALSE(joints.SetMotor(door.Joint, JointMotorMode::Off, 0.0f).Answer().Accepted());
    scene.Tick();
    EXPECT_FALSE(joints.Position(door.Joint).has_value());
}

TEST(JointVerbs, AHeldMotorDrivesOverTheJointsOwnAndGivesItBack)
{
    Scene scene;
    const HungDoor door(scene, DrivenTo(ToRadians(20.0f)));
    scene.Tick(120);
    JointOperations joints(scene.Entities(), scene.Joints());
    const PhysicsJoint before = scene.Kept(door.Joint);
    const VerbInvocation holder = HeldBy(door.Frame);
    EXPECT_TRUE(joints.HoldMotor(holder, door.Joint, JointMotorMode::Position, 70.0f).Answer().Accepted());
    scene.Tick(180);
    EXPECT_NEAR(*joints.Position(door.Joint), 70.0f, 1.5f);
    EXPECT_EQ(scene.Kept(door.Joint), before) << "a save made now keeps the joint's own motor";

    EXPECT_TRUE(joints.LetMotorGo(holder) == VerbAdmission::Accepted);
    scene.Tick(180);
    EXPECT_NEAR(*joints.Position(door.Joint), 20.0f, 1.5f);
}

TEST(JointVerbs, TheLatestHolderDrivesAndTheOneBeforeItDrivesAgain)
{
    Scene scene;
    const HungDoor door(scene, DrivenTo(0.0f));
    scene.Tick();
    JointOperations joints(scene.Entities(), scene.Joints());
    const auto hold = [&](std::uint64_t key, float degrees) {
        EXPECT_TRUE(joints.HoldMotor(HeldBy(door.Frame, key), door.Joint, JointMotorMode::Position, degrees)
                        .Answer().Accepted());
    };
    const auto settlesAt = [&](float degrees, const char* why) {
        scene.Tick(180);
        EXPECT_NEAR(*joints.Position(door.Joint), degrees, 1.5f) << why;
    };
    hold(1, 30.0f);
    hold(2, 60.0f);
    settlesAt(60.0f, "the latest drives");
    (void)joints.LetMotorGo(HeldBy(door.Frame, 2));
    settlesAt(30.0f, "the one before drives again");
    hold(2, 60.0f);
    (void)joints.LetMotorGo(HeldBy(door.Frame, 1));
    settlesAt(60.0f, "one that does not drive lets go unnoticed");
    hold(2, 45.0f);
    (void)joints.LetMotorGo(HeldBy(door.Frame, 2));
    settlesAt(0.0f, "taken twice by one holder is one hold");
}

TEST(JointVerbs, AHeldMotorOutlastsTheJointBeingMadeAgainAndItsOwnMotorBeingSet)
{
    Scene scene;
    const HungDoor door(scene, DrivenTo(0.0f));
    scene.Tick();
    JointOperations joints(scene.Entities(), scene.Joints());
    EXPECT_TRUE(joints.HoldMotor(HeldBy(door.Frame), door.Joint, JointMotorMode::Position, 50.0f)
                    .Answer().Accepted());
    EXPECT_TRUE(joints.SetMotor(door.Joint, JointMotorMode::Position, 10.0f).Answer().Accepted());
    scene.Tick(180);
    EXPECT_NEAR(*joints.Position(door.Joint), 50.0f, 1.5f) << "its own motor waits";

    scene.Sleep(Scene::kHere);
    scene.Tick();
    scene.Wake(Scene::kHere);
    scene.Tick(180);
    EXPECT_NEAR(*joints.Position(door.Joint), 50.0f, 1.5f) << "it was made again";
    (void)joints.LetMotorGo(HeldBy(door.Frame));
    scene.Tick(180);
    EXPECT_NEAR(*joints.Position(door.Joint), 10.0f, 1.5f);
}

TEST(JointVerbs, AMotorAJointCannotHaveIsNotHeld)
{
    Scene scene;
    const HungDoor door(scene, DrivenTo(0.0f));
    scene.Tick();
    JointOperations joints(scene.Entities(), scene.Joints());
    const auto refused = [&](EntityId joint, float strength) {
        return joints.HoldMotor(HeldBy(door.Frame), joint, JointMotorMode::Position, 40.0f, strength).Answer().Detail;
    };
    EXPECT_EQ(refused(door.Door, 0.0f), static_cast<std::uint16_t>(JointMotorRefusal::NoMotor));
    EXPECT_EQ(refused(door.Joint, -5.0f), static_cast<std::uint16_t>(JointMotorRefusal::OutOfRange));
    scene.Tick(120);
    EXPECT_NEAR(*joints.Position(door.Joint), 0.0f, 1.5f);
}
