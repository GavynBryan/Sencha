// What a save keeps of a joint, and what its authored form says.

#include "AuthoredJointScene.h"

#include <core/json/JsonParser.h>
#include <physics/AuthoredJoint.h>

#include <gtest/gtest.h>

#include <variant>

namespace
{
using Scene = AuthoredJointScene;

const IComponentSerializer& JointSerializer(Scene& scene)
{
    return *scene.Serializers.FindByType(ResolveComponentTypeId<PhysicsJoint>());
}
} // namespace

TEST(AuthoredJointSave, AHalfOpenDoorIsStillHalfOpenAfterALoad)
{
    Scene scene;
    const HungDoor door(scene, DrivenTo(0.8f));
    scene.Tick(120);
    ASSERT_NEAR(scene.PositionOf(door.Joint), 0.8f, 0.02f);
    const PersistentEntityId id = scene.Ref(door.Joint).Target;
    const std::vector<JsonValue> saved = scene.Save(Scene::kHere);

    Scene loaded;
    loaded.Load(saved, Scene::kHere);
    const EntityId joint = loaded.Find(id);
    loaded.Tick();
    ASSERT_TRUE(loaded.IsMade(joint));
    EXPECT_NEAR(loaded.PositionOf(joint), 0.8f, 0.02f);
    loaded.Tick(60);
    EXPECT_NEAR(loaded.PositionOf(joint), 0.8f, 0.02f) << "the motor is kept and still holds it";
}

TEST(AuthoredJointSave, ADoorComesBackWithItsZone)
{
    Scene scene;
    const HungDoor door(scene, DrivenTo(0.8f), Scene::kHere, Scene::kNextRoom);
    scene.Tick(120);
    const std::vector<JsonValue> saved = scene.Save(Scene::kNextRoom);
    scene.Unload(Scene::kNextRoom);
    scene.Tick(3);
    ASSERT_FALSE(scene.IsMade(door.Joint));
    scene.Wake(Scene::kNextRoom);
    scene.Load(saved, Scene::kNextRoom);
    scene.Tick();
    ASSERT_TRUE(scene.IsMade(door.Joint));
    EXPECT_NEAR(scene.PositionOf(door.Joint), 0.8f, 0.02f);
}

TEST(AuthoredJointSave, ABrokenJointIsStillBrokenAfterALoad)
{
    Scene scene;
    const EntityId crate = scene.Crate(Vec3d(0.0f, 9.0f, 0.0f));
    const EntityId joint = scene.Join({ .Kind = JointKind::Fixed, .B = scene.Named(crate), .BreakForce = 5.0f },
                                      Scene::At(Vec3d(0.0f, 9.0f, 0.0f)));
    scene.Tick(10);
    ASSERT_TRUE(scene.Kept(joint).Broken);

    Scene loaded;
    loaded.Load(scene.Save(Scene::kHere), Scene::kHere);
    const EntityId again = loaded.Find(scene.Ref(joint).Target);
    loaded.Edit(again).BreakForce = 0.0f; // made again, it would hold
    loaded.Tick(5);
    EXPECT_TRUE(loaded.Kept(again).Broken);
    EXPECT_FALSE(loaded.IsMade(again));
    EXPECT_TRUE(loaded.Joints().Broken().empty()) << "it broke before the save, not now";
}

TEST(AuthoredJointSave, ASaveMadeBeforeTheFirstStepHoldsTheJointOnceItIsLoadedAndStepped)
{
    Scene scene;
    const HungDoor door(scene, DrivenTo(0.6f));
    const PersistentEntityId id = scene.Ref(door.Joint).Target;
    ASSERT_FALSE(scene.Kept(door.Joint).Placed.Known) << "nothing has looked at it yet";
    const std::vector<JsonValue> saved = scene.Save(Scene::kHere);

    Scene loaded;
    loaded.Load(saved, Scene::kHere);
    const EntityId joint = loaded.Find(id);
    loaded.Tick(180);
    ASSERT_TRUE(loaded.IsMade(joint));
    EXPECT_TRUE(loaded.Kept(joint).Placed.Known);
    EXPECT_NEAR(loaded.PositionOf(joint), 0.6f, 0.02f);
}

TEST(AuthoredJointSave, OnlyASaveKnowsWhatTheJointKeeps)
{
    Scene scene;
    const HungDoor door(scene);
    scene.Tick();
    for (const bool save : { true, false })
    {
        const JsonValue record = WriteEntityRecord(scene.Reader(), door.Joint, scene.Serializers, scene.Context,
                                                   { .Declared = { .Authored = true, .Saved = true } },
                                                   save ? SceneRecordPurpose::Save : SceneRecordPurpose::Authoring);
        const JsonValue* joint = record.Find("PhysicsJoint");
        ASSERT_NE(joint, nullptr);
        EXPECT_NE(joint->Find("motor"), nullptr);
        EXPECT_NE(joint->Find("min_angle"), nullptr);
        for (const char* kept : { "broken", "break_told", "placed", "in_a", "in_b" })
            EXPECT_EQ(joint->Find(kept) != nullptr, save) << kept;
    }
    EXPECT_EQ(JointSerializer(scene).Persistence(), ComponentPersistence::Saved);
}

TEST(AuthoredJointSave, ASceneNamesTheKindAndTheEndsAndAnEmptyEndIsTheWorld)
{
    Scene scene;
    const EntityId door = scene.Solid(Scene::At(Vec3d(0.5f, 1.0f, 0.0f)), Vec3d(0.5f, 1.0f, 0.05f), BodyMotion::Dynamic);
    const std::string record = R"({"PhysicsJoint": {"kind": "hinge", "b": ")"
        + PersistentEntityIdToString(scene.Ref(door).Target) + R"(", "min_angle": 0, "max_angle": 1.5}})";
    const EntityId joint = scene.Place(Scene::At(Vec3d(0.0f, 1.0f, 0.0f)));
    ASSERT_TRUE(ReadEntityRecord(scene.Entities(), joint, *JsonParse(record), scene.Serializers, scene.Context));
    EXPECT_FLOAT_EQ(scene.Kept(joint).MaxAngle, 1.5f);
    EXPECT_TRUE(IsWorldEnd(scene.Kept(joint).A));
    scene.Tick();
    EXPECT_TRUE(scene.IsMade(joint));
}

TEST(AuthoredJointSave, AGripAndAnOvalConeAreKeptAndAreWhatTheJointIsMadeWith)
{
    Scene scene;
    const EntityId lamp = scene.Crate(Vec3d(0.0f, 4.0f, 0.0f));
    const std::string record = R"({"PhysicsJoint": {"kind": "swing_twist", "b": ")"
        + PersistentEntityIdToString(scene.Ref(lamp).Target)
        + R"(", "max_swing": 0.9, "max_swing_across": 0.25, "friction": 1.5}})";
    const EntityId joint = scene.Place(Scene::At(Vec3d(0.0f, 5.0f, 0.0f)));
    ASSERT_TRUE(ReadEntityRecord(scene.Entities(), joint, *JsonParse(record), scene.Serializers, scene.Context));
    const JsonValue written = WriteEntityRecord(scene.Reader(), joint, scene.Serializers, scene.Context,
                                                { .Declared = { .Authored = true, .Saved = true } },
                                                SceneRecordPurpose::Authoring);
    const EntityId again = scene.Place(Scene::At(Vec3d(0.0f, 5.0f, 0.0f)));
    ASSERT_TRUE(ReadEntityRecord(scene.Entities(), again, written, scene.Serializers, scene.Context));
    for (const EntityId entity : { joint, again })
    {
        EXPECT_FLOAT_EQ(scene.Kept(entity).MaxSwing, 0.9f);
        EXPECT_FLOAT_EQ(scene.Kept(entity).MaxSwingAcross, 0.25f);
        EXPECT_FLOAT_EQ(scene.Kept(entity).Friction, 1.5f);
    }

    const PhysicsJoint& kept = scene.Kept(joint);
    const auto made = std::get<SwingTwistConstraintDesc>(DescribeJoint(kept, {}, {}, Vec3d::One()));
    EXPECT_FLOAT_EQ(made.MaxSwing, 0.9f);
    EXPECT_FLOAT_EQ(made.MaxSwingAcross, 0.25f);
    EXPECT_FLOAT_EQ(made.Friction, 1.5f);
}
