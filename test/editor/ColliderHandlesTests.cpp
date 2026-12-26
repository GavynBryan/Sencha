// A sphere's radius and a capsule's ends and radius, dragged where the level
// holds the shape: whatever the entity's scale and turn and wherever the shape
// sits on it, a knob is on the surface and only what it measures changes.

#include "ObjectHandlesFixture.h"

#include "authoring/ColliderHandles.h"
#include "handles/CollisionShapeHandles.h"

#include <math/Angle.h>
#include <physics/components/Collider.h>

#include <functional>
#include <string>
#include <utility>

namespace
{
constexpr float kNear = 0.03f; // a pixel of this view is about this wide

class ColliderHandlesTest : public ObjectHandlesTest
{
protected:
    void SetUp() override
    {
        ObjectHandlesTest::SetUp();
        See(ViewportOrientation::Front);
    }

    void Place(const CollisionShape& shape, const Transform3f& pose = Transform3f::Identity())
    {
        Entity = Scene().CreateEntity(pose.Position);
        Scene().SetTransform(Entity, pose);
        Entities().AddComponent(Entity, Collider{ shape });
        SelectEntity(Entity);
    }

    ::World& Entities() { return Scene().GetRegistry().Components; }
    const CollisionShape& Authored() { return std::as_const(Entities()).TryGet<Collider>(Entity)->Shape; }
    PlacedCollisionShape InLevel()
    {
        return PlaceCollisionShape(Authored(), *Scene().TryGetWorldTransform(Entity));
    }

    static Vec3d AxisOf(const PlacedCollisionShape& capsule) { return capsule.Turn.RotateVector(Vec3d::Up()); }
    static float HeightOf(const PlacedCollisionShape& capsule)
    {
        return 2.0f * (capsule.Shape.HalfHeight + capsule.Shape.Radius);
    }
    static Vec3d EndOf(const PlacedCollisionShape& capsule, float end)
    {
        return capsule.Centre + AxisOf(capsule) * (end * HeightOf(capsule) * 0.5f);
    }

    EntityId Entity{};
};

// Turned, stretched unevenly and mirrored, with a capsule lying along the entity's X and off its origin.
Transform3f AwkwardPose()
{
    Transform3f pose;
    pose.Position = Vec3d(1.0f, 0.5f, -2.0f);
    pose.Rotation = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), ToRadians(25.0f));
    pose.Scale = Vec3d(2.0f, 0.5f, -1.5f);
    return pose;
}

CollisionShape LyingCapsule()
{
    CollisionShape shape = CollisionShape::MakeCapsule(0.2f, 0.4f);
    shape.Center = Vec3d(0.3f, -0.4f, 0.1f);
    shape.Orientation = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), ToRadians(90.0f));
    return shape;
}
} // namespace

TEST_F(ColliderHandlesTest, ASpheresRingIsItsSurfaceAndItsKnobSetsItsRadius)
{
    CollisionShape sphere = CollisionShape::MakeSphere(0.5f);
    sphere.Center = Vec3d(0.5f, 1.0f, 0.0f);
    Place(sphere, AwkwardPose());
    const PlacedCollisionShape before = InLevel();
    EXPECT_FLOAT_EQ(before.Shape.Radius, 1.0f) << "the largest scale's";
    EXPECT_LT((before.Centre - AwkwardPose().TransformPoint(sphere.Center)).Magnitude(), 1e-4f);

    const HandleMarks marks = Shown();
    ASSERT_EQ(marks.Knobs.size(), 1u);
    EXPECT_NEAR((marks.Knobs[0].World - before.Centre).Magnitude(), 1.0f, 1e-3f);

    Drag(marks.Knobs[0].World, before.Centre + Vec3d(0.0f, 1.5f, 0.0f));
    EXPECT_NEAR(InLevel().Shape.Radius, 1.5f, kNear);
    EXPECT_NEAR(Authored().Radius, 0.75f, kNear);
    EXPECT_EQ(Authored().Center, sphere.Center);
    Commands.Undo();
    EXPECT_EQ(Authored(), sphere);
    EXPECT_FALSE(Commands.CanUndo()) << "one step";
}

TEST_F(ColliderHandlesTest, ACapsulesEndIsDraggedAndTheOtherStaysWhereItWas)
{
    const std::pair<CollisionShape, Transform3f> cases[] = {
        { CollisionShape::MakeCapsule(0.25f, 0.5f), Transform3f::Identity() },
        { LyingCapsule(), AwkwardPose() },
    };
    for (const auto& [shape, pose] : cases)
        for (const float end : { 1.0f, -1.0f })
        {
            Place(shape, pose);
            const PlacedCollisionShape before = InLevel();
            const HandleMarks marks = Shown();
            ASSERT_EQ(marks.Knobs.size(), 3u) << "two ends and a radius";
            const Vec3d knob = marks.Knobs[end > 0.0f ? 0 : 1].World;
            EXPECT_LT((knob - EndOf(before, end)).Magnitude(), 1e-3f) << "the knob is on the end";

            Drag(knob, knob + AxisOf(before) * (end * 0.8f));
            const PlacedCollisionShape after = InLevel();
            EXPECT_NEAR(HeightOf(after), HeightOf(before) + 0.8f, kNear);
            EXPECT_NEAR(after.Shape.Radius, before.Shape.Radius, 1e-4f);
            EXPECT_LT((EndOf(after, -end) - EndOf(before, -end)).Magnitude(), 1e-3f);
            Commands.Undo();
            EXPECT_EQ(Authored(), shape);
        }
}

TEST_F(ColliderHandlesTest, ACapsulesWidthIsDraggedAndItsEndsStayWhereTheyWere)
{
    Place(LyingCapsule(), AwkwardPose());
    const PlacedCollisionShape before = InLevel();
    const Vec3d knob = Shown().Knobs[2].World;
    const Vec3d side = (knob - before.Centre).Normalized();
    EXPECT_NEAR(side.Dot(AxisOf(before)), 0.0f, 1e-3f);
    EXPECT_NEAR((knob - before.Centre).Magnitude(), before.Shape.Radius, 1e-3f);

    Drag(knob, before.Centre + side * 0.45f);
    const PlacedCollisionShape after = InLevel();
    EXPECT_NEAR(after.Shape.Radius, 0.45f, kNear);
    EXPECT_NEAR(HeightOf(after), HeightOf(before), 1e-3f);
    EXPECT_LT((after.Centre - before.Centre).Magnitude(), 1e-4f);
}

TEST_F(ColliderHandlesTest, ACapsuleIsNeverShorterThanItsCapsNorAnyRadiusLost)
{
    Place(CollisionShape::MakeCapsule(0.5f, 1.0f));
    const Vec3d lower = EndOf(InLevel(), -1.0f);
    Drag(Shown().Knobs[0].World, lower - Vec3d(0.0f, 2.0f, 0.0f));
    EXPECT_FLOAT_EQ(Authored().HalfHeight, 0.0f);
    EXPECT_FLOAT_EQ(Authored().Radius, 0.5f);
    EXPECT_LT((EndOf(InLevel(), -1.0f) - lower).Magnitude(), 1e-3f);

    Drag(Shown().Knobs[2].World, InLevel().Centre);
    EXPECT_GT(Authored().Radius, 0.0f);
    EXPECT_NEAR(HeightOf(InLevel()), 1.0f, 1e-3f);
}

TEST_F(ColliderHandlesTest, AViewDownACapsuleOffersItsWidthAlone)
{
    Place(CollisionShape::MakeCapsule(0.5f, 1.0f));
    See(ViewportOrientation::Top);
    ASSERT_EQ(Shown().Knobs.size(), 1u);
    Drag(Shown().Knobs[0].World, Vec3d(0.0f, 0.0f, 0.8f));
    EXPECT_NEAR(Authored().Radius, 0.8f, kNear) << "out from the axis in any direction";
}

TEST_F(ColliderHandlesTest, EveryInterruptionPutsAnUnfinishedDragBack)
{
    const std::pair<const char*, std::function<void()>> interruptions[] = {
        { "Escape", [this] { Escape(); } },
        { "the window losing focus", [this] { (void)Router.Route(FocusLostEvent{}); } },
        { "the workspace", [this] { Workspace.CancelOpenEdits(); } },
        { "undo", [this] { Commands.Undo(); } },
        { "deselecting", [this] { Select({}); (void)Shown(); } },
    };
    const CollisionShape capsule = CollisionShape::MakeCapsule(0.25f, 0.5f);
    for (const auto& [name, interrupt] : interruptions)
    {
        SCOPED_TRACE(name);
        Place(capsule);
        const Vec3d knob = Shown().Knobs[0].World;
        const Vec3d to = knob + Vec3d(0.0f, 1.0f, 0.0f);
        DragTo(knob, to);
        ASSERT_GT(Authored().HalfHeight, capsule.HalfHeight) << "previewed as it is dragged";
        interrupt();
        EXPECT_EQ(Authored(), capsule);
        Move(to + Vec3d(0.0f, 1.0f, 0.0f));
        EXPECT_EQ(Authored(), capsule) << "the pointer still down changed it again";
        Release(to);
        EXPECT_EQ(Authored(), capsule) << "letting go afterwards kept it";
        EXPECT_FALSE(Commands.CanUndo());
        EXPECT_FALSE(Router.PointerCaptured());
    }
}

TEST_F(ColliderHandlesTest, SavingMidDragKeepsWhatIsShownAsOneStep)
{
    const CollisionShape sphere = CollisionShape::MakeSphere(0.5f);
    Place(sphere);
    DragTo(Shown().Knobs[0].World, Vec3d(1.0f, 0.0f, 0.0f));
    Workspace.ResolvePendingEdits();
    EXPECT_NEAR(Authored().Radius, 1.0f, kNear);
    Commands.Undo();
    EXPECT_EQ(Authored(), sphere);
    EXPECT_FALSE(Commands.CanUndo());
}

TEST_F(ColliderHandlesTest, AShapeWithNothingToMeasureHasNone)
{
    Place(CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)));
    EXPECT_TRUE(Shown().Knobs.empty()) << "a box is resized by its faces";

    Transform3f flat;
    flat.Scale = Vec3d(1.0f, 0.0f, 1.0f);
    Place(CollisionShape::MakeCapsule(0.5f, 0.5f), flat);
    EXPECT_TRUE(Shown().Knobs.empty());

    Place(CollisionShape::MakeSphere(0.5f));
    ASSERT_FALSE(Shown().Knobs.empty());
    Collider cooked{ CollisionShape::MakeSphere(0.5f) };
    cooked.Mesh = CollisionShapeHandle{ 7 };
    Scene().SetComponent(Entity, cooked);
    EXPECT_TRUE(Shown().Knobs.empty()) << "a cooked mesh is the brush cook's";
}
