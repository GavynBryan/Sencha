// joint.set_motor, joint.position and joint.broken, through the catalog a level binds.

#include "AuthoredJointScene.h"

#include <authored/AuthoredApi.h>
#include <physics/JointVerbs.h>

#include <gtest/gtest.h>

namespace
{
using Scene = AuthoredJointScene;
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
