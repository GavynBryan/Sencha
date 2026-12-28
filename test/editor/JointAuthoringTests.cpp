// A joint authored the way a designer does it: placed from the create list, the rows
// its kind has, its ends picked from what has a collider, its limits dragged, and what
// is wrong with it said.

#include "ObjectHandlesFixture.h"

#include "authoring/EntityMarkers.h"
#include "authoring/PlaceIcons.h"

#include <math/Angle.h>
#include <physics/components/Collider.h>
#include <physics/components/PhysicsJoint.h>
#include <physics/components/RigidBody.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <zone/WorldConnectionComponents.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
class JointAuthoringTest : public ObjectHandlesTest
{
protected:
    void SetUp() override
    {
        ObjectHandlesTest::SetUp();
        Frame = Solid(Vec3d(-0.5f, 1.0f, 0.0f), std::nullopt);
        Door = Solid(Vec3d(0.5f, 1.0f, 0.0f), BodyMotion::Dynamic);
        Joint = Scene().CreateEntity(Vec3d(0.0f, 1.0f, 0.0f));
        Entities().AddComponent(Joint, PhysicsJoint{ .A = { {}, IdOf(Frame) }, .B = { {}, IdOf(Door) } });
        SelectEntity(Joint);
    }

    ::World& Entities() { return Scene().GetRegistry().Components; }
    PersistentEntityId IdOf(EntityId entity) { return Scene().PersistentIdOf(entity); }
    std::string TextOf(EntityId entity) { return PersistentEntityIdToString(IdOf(entity)); }

    EntityId Solid(Vec3d position, std::optional<BodyMotion> motion) { return SolidIn(Scene(), position, motion); }

    EntityId SolidIn(EditorScene& scene, Vec3d position, std::optional<BodyMotion> motion)
    {
        const EntityId entity = scene.CreateEntity(position);
        ::World& entities = scene.GetRegistry().Components;
        entities.AddComponent(entity, Collider{ CollisionShape::MakeBox(Vec3d(0.5f, 1.0f, 0.05f)) });
        if (motion)
            entities.AddComponent(entity, RigidBody{ .Motion = *motion });
        return entity;
    }

    // A portal on its edge, so that it faces along the line from a door to its hinge.
    void StandPortalIn(EditorScene& scene, const Vec3d& position)
    {
        const EntityId aperture = scene.CreateEntity(position);
        Transform3f pose = *scene.TryGetLocalTransform(aperture);
        pose.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f));
        scene.SetTransform(aperture, pose);
        scene.GetRegistry().Components.AddComponent(aperture, LinkAperture{});
    }

    const PhysicsJoint& Made() { return *std::as_const(Entities()).TryGet<PhysicsJoint>(Joint); }
    void Edit(const PhysicsJoint& joint) { Scene().SetComponent(Joint, joint); }

    // The joint's own rows, by key with the component's name taken off.
    std::vector<std::string> Rows()
    {
        std::vector<std::string> keys;
        for (const PropertyNode& group : Inspector.Nodes())
            if (group.Key == "PhysicsJoint")
                for (const PropertyNode& row : group.Children)
                    keys.push_back(row.Key.substr(group.Key.size() + 1));
        return keys;
    }
    bool Shows(std::string_view row)
    {
        const std::vector<std::string> rows = Rows();
        return std::ranges::find(rows, row) != rows.end();
    }

    bool IsDrawn(const Vec3d& from, const Vec3d& to)
    {
        ViewportAffordanceOutput output;
        Workspace.Affordances->Build(output);
        return std::ranges::any_of(output.Lines, [&](const EditorLineSegment& line) {
            return (line.A - from).Magnitude() < 1e-3f && (line.B - to).Magnitude() < 1e-3f;
        });
    }

    std::vector<Vec3d> FillsDrawn()
    {
        ViewportAffordanceOutput output;
        Workspace.Affordances->Build(output);
        std::vector<Vec3d> corners;
        for (const ColoredVertex& corner : output.FillTriangles)
            corners.push_back(corner.Position);
        return corners;
    }

    std::vector<std::string> Problems() { return ProblemsWith(Scene(), Joint); }

    std::vector<std::string> ProblemsWith(EditorScene& scene, EntityId joint)
    {
        Workspace.World.Revalidate();
        std::vector<std::string> said;
        for (const ContentRiskRecord& record : Workspace.World.ValidationRecords())
            if (record.Kind == ContentRiskSourceKind::Entity && record.SourceId == scene.PersistentIdOf(joint).Value)
                said.push_back(record.RuleId + ": " + record.Message);
        return said;
    }

    EntityId Frame{};
    EntityId Door{};
    EntityId Joint{};
};

bool Says(const std::vector<std::string>& problems, std::string_view text)
{
    return problems.size() == 1 && problems.front().find(text) != std::string::npos;
}
} // namespace

TEST_F(JointAuthoringTest, AJointIsPlacedFromTheCreateListWithAMarkerOfItsOwn)
{
    const IComponentSerializer* serializer = EditorSceneSerializers().FindByJsonKey("PhysicsJoint");
    ASSERT_NE(serializer, nullptr);
    EXPECT_EQ(serializer->Placement().Label, "Joint");
    EXPECT_NE(PlaceIconOf(*serializer), IconId::None);
}

TEST_F(JointAuthoringTest, OnlyTheRowsItsKindUsesAreShownInTheOrderTheyAreDeclared)
{
    EXPECT_EQ(Rows(), (std::vector<std::string>{ "kind", "a", "b", "ends_collide", "min_angle", "max_angle", "friction", "motor",
                                                 "motor_max_force", "motor_acceleration", "break_force", "break_torque",
                                                 "valid" }));
    ASSERT_EQ(Inspector.CommitEdit("PhysicsJoint/kind", "pulley"), PropertyEditResult::Applied);
    EXPECT_EQ(Made().Kind, JointKind::Pulley);
    EXPECT_TRUE(Shows("second_wheel"));
    EXPECT_TRUE(Shows("rope_length"));
    EXPECT_TRUE(Shows("offset_a"));
    for (const char* row : { "min_angle", "motor", "motor_target", "max_distance", "break_torque", "broken", "break_told", "placed" })
        EXPECT_FALSE(Shows(row)) << row;
    Commands.Undo();
    EXPECT_EQ(Made().Kind, JointKind::Hinge);
}

TEST_F(JointAuthoringTest, AnglesAreEditedInDegreesAndEachEditIsAStep)
{
    ASSERT_EQ(Inspector.CommitEdit("PhysicsJoint/max_angle", "90"), PropertyEditResult::Applied);
    EXPECT_NEAR(Made().MaxAngle, ToRadians(90.0f), 1e-5f);
    ASSERT_EQ(Inspector.CommitEdit("PhysicsJoint/motor", "position"), PropertyEditResult::Applied);
    EXPECT_TRUE(Shows("motor_target"));
    ASSERT_EQ(Inspector.CommitEdit("PhysicsJoint:motor_target", "-45"), PropertyEditResult::Applied);
    EXPECT_NEAR(Made().MotorTarget, ToRadians(-45.0f), 1e-5f);
    Commands.Undo();
    EXPECT_FLOAT_EQ(Made().MotorTarget, 0.0f);

    ASSERT_EQ(Inspector.CommitEdit("PhysicsJoint/kind", "slider"), PropertyEditResult::Applied);
    ASSERT_EQ(Inspector.CommitEdit("PhysicsJoint:motor_target", "0.75"), PropertyEditResult::Applied);
    EXPECT_FLOAT_EQ(Made().MotorTarget, 0.75f) << "a slider's is in metres";
}

TEST_F(JointAuthoringTest, AnEndIsPickedFromWhatHasAColliderAndEmptyIsTheWorld)
{
    const EntityId bare = Scene().CreateEntity(Vec3d(3.0f, 0.0f, 0.0f));
    const EntityId brush = AddBrush(Vec3d(6.0f, 0.0f, 0.0f));
    Entities().AddComponent(brush, Collider{ .IsTrigger = true }); // as a trigger volume has
    const std::vector<EntityReferenceChoice> choices = Inspector.ReferenceChoices("PhysicsJoint:a");
    const auto offered = [&](EntityId entity) {
        return std::ranges::any_of(choices, [&](const auto& choice) { return choice.Value == TextOf(entity); });
    };
    EXPECT_TRUE(offered(Door));
    EXPECT_FALSE(offered(bare));
    EXPECT_FALSE(offered(brush));
    EXPECT_FALSE(offered(Joint));
    EXPECT_EQ(Inspector.CommitEdit("PhysicsJoint:a", TextOf(bare)), PropertyEditResult::Refused);

    ASSERT_EQ(Inspector.CommitEdit("PhysicsJoint:a", ""), PropertyEditResult::Applied);
    EXPECT_TRUE(IsWorldEnd(Made().A));
    EXPECT_TRUE(Problems().empty()) << "a door may hang from the world";
    for (const PropertyNode& group : Inspector.Nodes())
        if (group.Key == "PhysicsJoint")
        {
            const auto row = std::ranges::find(group.Children, "PhysicsJoint:a", &PropertyNode::Key);
            ASSERT_NE(row, group.Children.end());
            EXPECT_TRUE(row->Value.empty());
            EXPECT_NE(row->Reading.find("world"), std::string::npos);
        }
    Commands.Undo();
    EXPECT_EQ(Made().A.Target, IdOf(Frame));
}

TEST_F(JointAuthoringTest, WhatIsWrongWithItIsSaid)
{
    EXPECT_TRUE(Problems().empty());
    const PhysicsJoint good = Made();

    PhysicsJoint joint = good;
    joint.B = joint.A;
    Edit(joint);
    EXPECT_TRUE(Says(Problems(), "Both ends are the same thing"));

    joint = good;
    joint.B = {};
    Edit(joint);
    EXPECT_TRUE(Says(Problems(), "Neither end can move"));

    joint.A = {};
    Edit(joint);
    EXPECT_TRUE(Says(Problems(), "Neither end can move"));

    joint = good;
    joint.A = { {}, IdOf(Scene().CreateEntity(Vec3d(3.0f, 0.0f, 0.0f))) };
    Edit(joint);
    EXPECT_TRUE(Says(Problems(), "End A has no collider"));

    joint.A = { {}, IdOf(AddBrush(Vec3d(6.0f, 0.0f, 0.0f))) };
    Edit(joint);
    EXPECT_TRUE(Says(Problems(), "End A is a brush"));

    joint = good;
    joint.MinAngle = 0.5f;
    Edit(joint);
    EXPECT_TRUE(Says(Problems(), "The limits leave out zero"));
    EXPECT_FALSE(Shows("valid"));

    Edit(good);
    EXPECT_TRUE(Problems().empty());
}

TEST_F(JointAuthoringTest, APortalBetweenTheJointAndAnEndIsSaid)
{
    const EntityId aperture = Scene().CreateEntity(Vec3d(0.25f, 1.0f, 0.0f));
    Transform3f pose = *Scene().TryGetLocalTransform(aperture);
    pose.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f));
    Scene().SetTransform(aperture, pose);
    Entities().AddComponent(aperture, LinkAperture{});
    EXPECT_TRUE(Says(Problems(), "portal"));
    pose.Position = Vec3d(0.25f, 9.0f, 0.0f);
    Scene().SetTransform(aperture, pose);
    EXPECT_TRUE(Problems().empty());
}

TEST_F(JointAuthoringTest, APortalOfAnotherDocumentIsInAnotherFrameAndIsNotCounted)
{
    const ZoneId second = AddSecondZone();
    EditorScene& other = Workspace.World.ZoneDocument(second)->GetScene();
    StandPortalIn(other, Vec3d(0.25f, 1.0f, 0.0f));
    EXPECT_TRUE(Problems().empty()) << "it stands between them only if the two documents shared a frame";

    const EntityId farDoor = SolidIn(other, Vec3d(0.5f, 1.0f, 0.0f), BodyMotion::Dynamic);
    PhysicsJoint joint = Made();
    joint.B = { {}, other.PersistentIdOf(farDoor) };
    Edit(joint);
    StandPortalIn(Scene(), Vec3d(0.25f, 1.0f, 0.0f));
    EXPECT_TRUE(Problems().empty()) << "nor is an end of another document, with a portal of this one between";
}

TEST_F(JointAuthoringTest, APortalBetweenTheJointAndAnEndOfItsOwnOtherDocumentIsSaid)
{
    const ZoneId second = AddSecondZone();
    EditorScene& other = Workspace.World.ZoneDocument(second)->GetScene();
    const EntityId leaf = SolidIn(other, Vec3d(0.5f, 1.0f, 0.0f), BodyMotion::Dynamic);
    const EntityId hinge = other.CreateEntity(Vec3d(0.0f, 1.0f, 0.0f));
    other.GetRegistry().Components.AddComponent(hinge, PhysicsJoint{ .B = { {}, other.PersistentIdOf(leaf) } });
    EXPECT_TRUE(ProblemsWith(other, hinge).empty());
    StandPortalIn(other, Vec3d(0.25f, 1.0f, 0.0f));
    EXPECT_TRUE(Says(ProblemsWith(other, hinge), "portal"));
}

TEST_F(JointAuthoringTest, AnEndInAnotherOpenZoneIsFoundAndOneInAClosedZoneIsNotJudged)
{
    const ZoneId second = AddSecondZone();
    EditorScene& other = Workspace.World.ZoneDocument(second)->GetScene();
    const EntityId wall = other.CreateEntity(Vec3d(-0.5f, 1.0f, 0.0f));
    PhysicsJoint joint = Made();
    joint.A = { {}, other.PersistentIdOf(wall) };
    Edit(joint);
    EXPECT_TRUE(Says(Problems(), "End A has no collider"));

    ASSERT_TRUE(Workspace.World.UnloadZone(second));
    EXPECT_TRUE(Problems().empty()) << "the zone that holds it is not open, so it is not known to be gone";
}

TEST_F(JointAuthoringTest, AnEndThatWasDeletedIsSaidAndOneInNoZoneAtAllIsToo)
{
    const EntityId leaf = Solid(Vec3d(3.0f, 1.0f, 0.0f), BodyMotion::Dynamic);
    const PersistentEntityId id = IdOf(leaf);
    PhysicsJoint joint = Made();
    joint.B = { {}, id };
    Edit(joint);
    EXPECT_TRUE(Problems().empty());

    Scene().DestroyEntity(leaf);
    EXPECT_TRUE(Says(Problems(), "End B names something that is not in the level"));
    joint.A = { {}, PersistentEntityId{ 0x1234 } };
    Edit(joint);
    std::vector<std::string> said = Problems();
    ASSERT_EQ(said.size(), 2u);
    EXPECT_NE(said[0].find("End A"), std::string::npos);
    EXPECT_NE(said[0].find("physics.joint.end_missing"), std::string::npos);
    EXPECT_NE(said[1].find("End B"), std::string::npos);
}

TEST_F(JointAuthoringTest, ItIsDrawnWithItsAxisItsLimitsAndALineToEachEnd)
{
    const Vec3d at(0.0f, 1.0f, 0.0f);
    EXPECT_TRUE(IsDrawn(at, Vec3d(-0.5f, 1.0f, 0.0f)));
    EXPECT_TRUE(IsDrawn(at, Vec3d(0.5f, 1.0f, 0.0f)));
    EXPECT_TRUE(IsDrawn(at - Vec3d::Up() * 0.5f, at + Vec3d::Up() * 0.5f)) << "the axis";

    PhysicsJoint joint = Made();
    joint.MinAngle = 0.0f;
    joint.MaxAngle = ToRadians(90.0f);
    Edit(joint);
    EXPECT_TRUE(IsDrawn(at, at + Vec3d(0.0f, 0.0f, -0.5f))) << "a quarter turn about up leads from right to forward";

    joint.Kind = JointKind::Pulley;
    Edit(joint);
    EXPECT_TRUE(IsDrawn(at, Vec3d(2.0f, 1.0f, 0.0f))) << "from wheel to wheel";
    EXPECT_TRUE(IsDrawn(Vec3d(2.0f, 1.0f, 0.0f), Vec3d(0.5f, 1.0f, 0.0f)));
}

TEST_F(JointAuthoringTest, ALimitIsDraggedOnItsOwnSideOfZero)
{
    const Vec3d at(0.0f, 1.0f, 0.0f);

    PhysicsJoint joint = Made();
    joint.MinAngle = 0.0f;
    joint.MaxAngle = ToRadians(90.0f);
    Edit(joint);
    ASSERT_EQ(Shown().Knobs.size(), 2u) << "a hinge's two, and none of a slider's";
    Drag(Shown().Knobs[1].World, at + Vec3d(1.0f, 0.0f, -1.0f));
    EXPECT_NEAR(ToDegrees(Made().MaxAngle), 45.0f, 1.0f);
    Drag(Shown().Knobs[1].World, at + Vec3d(1.0f, 0.0f, 0.5f));
    EXPECT_FLOAT_EQ(Made().MaxAngle, 0.0f) << "never below zero";
    Drag(Shown().Knobs[0].World, at + Vec3d(0.0f, 0.0f, 1.0f));
    EXPECT_NEAR(ToDegrees(Made().MinAngle), -90.0f, 1.0f);
    Commands.Undo();
    EXPECT_FLOAT_EQ(Made().MinAngle, 0.0f);

    See(ViewportOrientation::Front);
    joint.Kind = JointKind::Slider;
    joint.MaxPosition = 1.0f;
    Edit(joint);
    ASSERT_EQ(Shown().Knobs.size(), 2u);
    Drag(Shown().Knobs[1].World, at + Vec3d(0.3f, 2.5f, 0.0f));
    EXPECT_NEAR(Made().MaxPosition, 2.5f, 0.05f);
}

TEST_F(JointAuthoringTest, ASwingAndTwistsOvalConeIsDrawnAndEachWidthIsDraggedOnItsRim)
{
    const Vec3d at(0.0f, 1.0f, 0.0f);
    PhysicsJoint joint = Made();
    joint.Kind = JointKind::SwingTwist;
    joint.MaxSwing = ToRadians(50.0f);
    joint.MaxSwingAcross = ToRadians(20.0f);
    Edit(joint);
    // Half a metre of cone leaning toward `side`.
    const auto rim = [&](float degrees, const Vec3d& side) {
        return at + (Vec3d::Up() * std::cos(ToRadians(degrees)) + side * std::sin(ToRadians(degrees))) * 0.5f;
    };
    for (const float way : { 1.0f, -1.0f })
    {
        EXPECT_TRUE(IsDrawn(at, rim(50.0f, Vec3d::Right() * way)));
        EXPECT_TRUE(IsDrawn(at, rim(20.0f, Vec3d::Forward() * way)));
    }

    struct Width
    {
        float PhysicsJoint::* Of;
        Vec3d Toward;
        ViewportOrientation SeenFrom;
    };
    const Width widths[] = { { &PhysicsJoint::MaxSwing, Vec3d::Right(), ViewportOrientation::Front },
                             { &PhysicsJoint::MaxSwing, Vec3d::Right(), ViewportOrientation::Top },
                             { &PhysicsJoint::MaxSwingAcross, Vec3d::Forward(), ViewportOrientation::Right },
                             { &PhysicsJoint::MaxSwingAcross, Vec3d::Forward(), ViewportOrientation::Top } };
    for (const Width& width : widths)
    {
        const bool across = width.Of == &PhysicsJoint::MaxSwingAcross;
        SCOPED_TRACE(testing::Message() << "across " << across << " seen from " << static_cast<int>(width.SeenFrom));
        See(width.SeenFrom);
        const HandleMarks marks = Shown();
        ASSERT_EQ(marks.Knobs.size(), 2u) << "a cone's two, and none of a hinge's";
        const Vec3d knob = marks.Knobs[across ? 1 : 0].World;
        EXPECT_LT((knob - rim(ToDegrees(joint.*width.Of), width.Toward)).Magnitude(), 1e-3f)
            << "the knob is on the rim that is drawn";
        EXPECT_TRUE(FillsDrawn().empty());
        Move(knob);
        (void)Shown();
        const std::vector<Vec3d> filled = FillsDrawn();
        ASSERT_FALSE(filled.empty()) << "the fan of the pointed knob";
        for (const Vec3d& corner : filled)
            EXPECT_NEAR((corner - at).Dot(width.Toward.Cross(Vec3d::Up())), 0.0f, 1e-3f) << "and not the other's";
        Move(Vec3d(5.0f, 5.0f, 5.0f));
        (void)Shown();
        Drag(knob, rim(60.0f, width.Toward));
        PhysicsJoint expected = joint;
        expected.*width.Of = Made().*width.Of;
        EXPECT_NEAR(ToDegrees(Made().*width.Of), 60.0f, 1.0f);
        EXPECT_EQ(Made(), expected) << "and the other width is as it was";
        EXPECT_TRUE(IsDrawn(at, rim(ToDegrees(Made().*width.Of), width.Toward)));
        Commands.Undo();
        EXPECT_EQ(Made(), joint) << "one step";
        EXPECT_FALSE(Commands.CanUndo());
    }

    See(ViewportOrientation::Front);
    DragTo(Shown().Knobs[0].World, rim(120.0f, Vec3d::Right()));
    EXPECT_GT(ToDegrees(Made().MaxSwing), 90.0f) << "past flat";
    Escape();
    EXPECT_EQ(Made(), joint);
}

TEST_F(JointAuthoringTest, OnlyAJointThatMovesHasAGripAndABallThatGripsATorqueToBreakAt)
{
    for (const auto& [kind, grips] : { std::pair{ "ball", true }, { "hinge", true }, { "slider", true },
                                       { "swing_twist", true }, { "fixed", false }, { "distance", false },
                                       { "pulley", false } })
    {
        SCOPED_TRACE(kind);
        (void)Inspector.CommitEdit("PhysicsJoint/kind", kind);
        EXPECT_EQ(Shows("friction"), grips);
        EXPECT_EQ(Shows("max_swing_across"), std::string_view(kind) == "swing_twist");
    }
    ASSERT_EQ(Inspector.CommitEdit("PhysicsJoint/kind", "ball"), PropertyEditResult::Applied);
    EXPECT_FALSE(Shows("break_torque"));
    ASSERT_EQ(Inspector.CommitEdit("PhysicsJoint/friction", "0.5"), PropertyEditResult::Applied);
    EXPECT_FLOAT_EQ(Made().Friction, 0.5f);
    EXPECT_TRUE(Shows("break_torque"));
}
