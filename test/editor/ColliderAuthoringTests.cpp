// A collider authored on an entity the way a designer does it: drawn where the
// body will hold it, its rows the ones its shape has, resized by handles, fitted
// to the entity's mesh, and scaled with the entity -- every edit undoable.

#include "WorkspaceFixture.h"

#include "authoring/ColliderEditorAdapter.h"
#include "authoring/ComponentPropertySource.h"
#include "document/EditorDocument.h"

#include <core/text/ValueText.h>
#include <physics/CollisionProfiles.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>

#include <cstring>
#include <memory>
#include <string_view>
#include <vector>

namespace
{
class ColliderAuthoringTest : public WorkspaceTest
{
protected:
    void SetUp() override
    {
        WorkspaceTest::SetUp();
        Inspector = std::make_unique<ComponentPropertySource>(Workspace.World, Workspace.Selection,
                                                              Workspace.Commands, Workspace.Affordances->Registry());
    }

    ::World& Entities() { return Scene().GetRegistry().Components; }

    EntityId Crate(Vec3d scale = Vec3d::One())
    {
        const EntityId entity = Scene().CreateEntity(Vec3d(0.0f, 0.0f, 0.0f));
        Transform3f transform = *Scene().TryGetLocalTransform(entity);
        transform.Scale = scale;
        Scene().SetTransform(entity, transform);
        SelectEntity(entity);
        return entity;
    }

    const Collider& ColliderOn(EntityId entity) { return *Entities().TryGet<Collider>(entity); }

    static const PropertyNode* Find(const std::vector<PropertyNode>& nodes, std::string_view key)
    {
        for (const PropertyNode& node : nodes)
        {
            if (node.Key == key)
                return &node;
            if (const PropertyNode* child = Find(node.Children, key))
                return child;
        }
        return nullptr;
    }

    EditorComponentInspectorContext Context(EntityId entity)
    {
        return EditorComponentInspectorContext{ .World = Workspace.World,
                                                .Document = Workspace.ActiveDocument(),
                                                .Scene = Scene(),
                                                .Selection = Workspace.Selection,
                                                .Commands = Workspace.Commands,
                                                .Entity = entity };
    }

    std::unique_ptr<ComponentPropertySource> Inspector;
};
} // namespace

TEST_F(ColliderAuthoringTest, AColliderShowsTheRowsItsShapeHasAndEachEditIsAStep)
{
    const EntityId crate = Crate();
    ASSERT_EQ(Inspector->Act("components", "add", "collider"), PropertyEditResult::Applied);
    ASSERT_TRUE(Entities().HasComponent<Collider>(crate));

    std::vector<PropertyNode> rows = Inspector->Nodes();
    ASSERT_NE(Find(rows, "collider:shape"), nullptr);
    EXPECT_EQ(Find(rows, "collider:shape")->Value, "Box");
    ASSERT_NE(Find(rows, "collider:size"), nullptr);
    EXPECT_EQ(Find(rows, "collider:radius"), nullptr) << "a box offered a radius";
    EXPECT_EQ(Find(rows, "collider:shape/half_extents"), nullptr) << "the raw shape fields were shown too";

    ASSERT_EQ(Inspector->CommitEdit("collider:size", "2, 4, 6"), PropertyEditResult::Applied);
    EXPECT_EQ(ColliderOn(crate).Shape.HalfExtents, Vec3d(1.0f, 2.0f, 3.0f));

    ASSERT_EQ(Inspector->CommitEdit("collider:shape", "Sphere"), PropertyEditResult::Applied);
    EXPECT_EQ(ColliderOn(crate).Shape.Type, CollisionShapeType::Sphere);
    EXPECT_FLOAT_EQ(ColliderOn(crate).Shape.Radius, 3.0f) << "the sphere did not keep the box's room";
    rows = Inspector->Nodes();
    EXPECT_EQ(Find(rows, "collider:size"), nullptr);
    ASSERT_NE(Find(rows, "collider:radius"), nullptr);

    ASSERT_EQ(Inspector->CommitEdit("collider:sensor", "true"), PropertyEditResult::Applied);
    EXPECT_TRUE(ColliderOn(crate).IsTrigger);

    Workspace.Commands.Undo();
    Workspace.Commands.Undo();
    EXPECT_EQ(ColliderOn(crate).Shape.Type, CollisionShapeType::Box);
    EXPECT_FALSE(ColliderOn(crate).IsTrigger);
    EXPECT_EQ(ColliderOn(crate).Shape.HalfExtents, Vec3d(1.0f, 2.0f, 3.0f));
}

TEST_F(ColliderAuthoringTest, ACapsuleKeepsItsHeightWhileItsRadiusChanges)
{
    const EntityId crate = Crate();
    ASSERT_EQ(Inspector->Act("components", "add", "collider"), PropertyEditResult::Applied);
    ASSERT_EQ(Inspector->CommitEdit("collider:shape", "Capsule"), PropertyEditResult::Applied);
    ASSERT_EQ(Inspector->CommitEdit("collider:height", "3"), PropertyEditResult::Applied);
    ASSERT_EQ(Inspector->CommitEdit("collider:radius", "0.25"), PropertyEditResult::Applied);
    const CollisionShape& shape = ColliderOn(crate).Shape;
    EXPECT_FLOAT_EQ(shape.Radius, 0.25f);
    EXPECT_FLOAT_EQ(2.0f * (shape.HalfHeight + shape.Radius), 3.0f);
}

TEST_F(ColliderAuthoringTest, AScaledEntitySaysHowBigItsColliderIsInTheLevel)
{
    const EntityId crate = Crate(Vec3d(2.0f, 1.0f, 3.0f));
    ASSERT_EQ(Inspector->Act("components", "add", "collider"), PropertyEditResult::Applied);
    ASSERT_EQ(Inspector->CommitEdit("collider:size", "1, 1, 1"), PropertyEditResult::Applied);
    const std::vector<PropertyNode> rows = Inspector->Nodes();
    const PropertyNode* scaled = Find(rows, "collider:scaled");
    ASSERT_NE(scaled, nullptr);
    EXPECT_EQ(scaled->Value, "2, 1, 3 m across");
    (void)crate;
}

TEST_F(ColliderAuthoringTest, AColliderIsFittedToItsEntitysMeshWhenAddedAndOnRequest)
{
    const EntityId crate = Crate();
    const Aabb3d mesh = Aabb3d::FromMinMax(Vec3d(-1.0f, 0.0f, -0.5f), Vec3d(1.0f, 2.0f, 0.5f));
    const std::unique_ptr<IEditorComponentAdapter> adapter =
        MakeColliderEditorAdapter([mesh](const EditorDocument&, EntityId) { return std::optional<Aabb3d>(mesh); });

    Collider added;
    std::vector<std::byte> bytes(sizeof(Collider));
    std::memcpy(bytes.data(), &added, sizeof(Collider));
    adapter->PrepareAdded(Context(crate), bytes);
    std::memcpy(&added, bytes.data(), sizeof(Collider));
    EXPECT_EQ(added.Shape.Type, CollisionShapeType::Box);
    EXPECT_EQ(added.Shape.HalfExtents, Vec3d(1.0f, 1.0f, 0.5f));
    EXPECT_EQ(added.Shape.Center, Vec3d(0.0f, 1.0f, 0.0f)) << "the box was not around the mesh";

    // A collider sized by hand comes back to the mesh in one step.
    Entities().AddComponent<Collider>(crate, Collider{ CollisionShape::MakeSphere(0.2f) });
    EditorComponentInspectorContext context = Context(crate);
    const std::vector<PropertyNode> rows = adapter->InspectorNodes(context);
    ASSERT_FALSE(rows.empty());
    ASSERT_EQ(rows.front().Descriptor.Verbs.size(), 1u) << "a meshed entity offered no fit";
    ASSERT_EQ(adapter->ActInspector(context, "shape", "fit", ""), PropertyEditResult::Applied);
    EXPECT_FLOAT_EQ(ColliderOn(crate).Shape.Radius, 1.0f);
    EXPECT_EQ(ColliderOn(crate).Shape.Center, Vec3d(0.0f, 1.0f, 0.0f));
    Workspace.Commands.Undo();
    EXPECT_FLOAT_EQ(ColliderOn(crate).Shape.Radius, 0.2f);
}

TEST_F(ColliderAuthoringTest, ASelectedBoxIsDrawnAndItsHandlesResizeItInTheEntitysFrame)
{
    const EntityId crate = Crate(Vec3d(2.0f, 1.0f, 1.0f));
    Entities().AddComponent<Collider>(crate, Collider{ CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)) });

    ViewportAffordanceOutput output;
    Workspace.Affordances->Build(output);
    EXPECT_GE(output.Lines.size(), 12u) << "the box was not drawn";
    ASSERT_EQ(output.Aabbs.size(), 1u);
    EXPECT_EQ(output.Aabbs.front().LocalToWorld.Scale, Vec3d(2.0f, 1.0f, 1.0f));

    // The +X face dragged out by half a unit of the box's own frame.
    std::unique_ptr<IValueEditTransaction<Aabb3d>> edit = output.Aabbs.front().BeginEdit();
    edit->Commit(Aabb3d::FromMinMax(Vec3d(-0.5f, -0.5f, -0.5f), Vec3d(1.0f, 0.5f, 0.5f)));
    EXPECT_FLOAT_EQ(ColliderOn(crate).Shape.HalfExtents.X, 0.75f);
    EXPECT_FLOAT_EQ(ColliderOn(crate).Shape.Center.X, 0.25f) << "the opposite face moved";
    Workspace.Commands.Undo();
    EXPECT_FLOAT_EQ(ColliderOn(crate).Shape.HalfExtents.X, 0.5f);
    EXPECT_FLOAT_EQ(ColliderOn(crate).Shape.Center.X, 0.0f);
}

TEST_F(ColliderAuthoringTest, UndoWhileABoxIsDraggedPutsItBackAndLettingGoKeepsNothing)
{
    const EntityId crate = Crate();
    const CollisionShape box = CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f));
    Entities().AddComponent<Collider>(crate, Collider{ box });
    ViewportAffordanceOutput output;
    Workspace.Affordances->Build(output);
    ASSERT_EQ(output.Aabbs.size(), 1u);
    const Aabb3d wider = Aabb3d::FromMinMax(Vec3d(-0.5f, -0.5f, -0.5f), Vec3d(1.0f, 0.5f, 0.5f));

    std::unique_ptr<IValueEditTransaction<Aabb3d>> edit = output.Aabbs.front().BeginEdit();
    edit->Preview(wider);
    ASSERT_FLOAT_EQ(ColliderOn(crate).Shape.HalfExtents.X, 0.75f);
    Workspace.Commands.Undo();
    EXPECT_EQ(ColliderOn(crate).Shape, box);
    edit->Commit(wider);
    EXPECT_EQ(ColliderOn(crate).Shape, box);
    EXPECT_FALSE(Workspace.Commands.CanUndo());
}

TEST_F(ColliderAuthoringTest, TheMotionRowGivesTheColliderABodyAndStaticTakesItAway)
{
    const EntityId crate = Crate();
    ASSERT_EQ(Inspector->Act("components", "add", "collider"), PropertyEditResult::Applied);
    std::vector<PropertyNode> rows = Inspector->Nodes();
    ASSERT_NE(Find(rows, "collider:motion"), nullptr) << "the collider offers no motion";
    EXPECT_EQ(Find(rows, "collider:motion")->Value, "Static");
    EXPECT_FALSE(Entities().HasComponent<RigidBody>(crate));

    ASSERT_EQ(Inspector->CommitEdit("collider:motion", "Dynamic"), PropertyEditResult::Applied);
    ASSERT_TRUE(Entities().HasComponent<RigidBody>(crate));
    EXPECT_EQ(Entities().TryGet<RigidBody>(crate)->Motion, BodyMotion::Dynamic);
    EXPECT_EQ(Find(Inspector->Nodes(), "collider:motion")->Value, "Dynamic");

    ASSERT_EQ(Inspector->CommitEdit("collider:motion", "Kinematic"), PropertyEditResult::Applied);
    EXPECT_EQ(Entities().TryGet<RigidBody>(crate)->Motion, BodyMotion::Kinematic);
    EXPECT_EQ(Inspector->CommitEdit("collider:motion", "Kinematic"), PropertyEditResult::Unchanged);

    ASSERT_EQ(Inspector->CommitEdit("collider:motion", "Static"), PropertyEditResult::Applied);
    EXPECT_FALSE(Entities().HasComponent<RigidBody>(crate));

    Workspace.Commands.Undo();
    ASSERT_TRUE(Entities().HasComponent<RigidBody>(crate));
    EXPECT_EQ(Entities().TryGet<RigidBody>(crate)->Motion, BodyMotion::Kinematic);
    Workspace.Commands.Undo();
    EXPECT_EQ(Entities().TryGet<RigidBody>(crate)->Motion, BodyMotion::Dynamic);
    Workspace.Commands.Undo();
    EXPECT_FALSE(Entities().HasComponent<RigidBody>(crate));
}

TEST_F(ColliderAuthoringTest, AColliderOffersItsFrictionAndBounceAndEachEditIsAStep)
{
    const EntityId crate = Crate();
    ASSERT_EQ(Inspector->Act("components", "add", "collider"), PropertyEditResult::Applied);
    std::vector<PropertyNode> rows = Inspector->Nodes();
    ASSERT_NE(Find(rows, "collider:friction"), nullptr);
    ASSERT_NE(Find(rows, "collider:restitution"), nullptr);
    EXPECT_NEAR(*ParseNumber(Find(rows, "collider:friction")->Value), 0.2, 1e-6);
    EXPECT_EQ(*ParseNumber(Find(rows, "collider:restitution")->Value), 0.0);

    ASSERT_EQ(Inspector->CommitEdit("collider:friction", "0.9"), PropertyEditResult::Applied);
    ASSERT_EQ(Inspector->CommitEdit("collider:restitution", "0.5"), PropertyEditResult::Applied);
    EXPECT_FLOAT_EQ(ColliderOn(crate).Friction, 0.9f);
    EXPECT_FLOAT_EQ(ColliderOn(crate).Restitution, 0.5f);
    EXPECT_EQ(Inspector->CommitEdit("collider:friction", "-1"), PropertyEditResult::Refused);
    ASSERT_EQ(Inspector->CommitEdit("collider:restitution", "1.5"), PropertyEditResult::Applied);
    EXPECT_FLOAT_EQ(ColliderOn(crate).Restitution, 1.0f) << "a bounce past the range was not held to it";
    Workspace.Commands.Undo();
    EXPECT_FLOAT_EQ(ColliderOn(crate).Restitution, 0.5f);

    Workspace.Commands.Undo();
    EXPECT_FLOAT_EQ(ColliderOn(crate).Restitution, 0.0f);
    Workspace.Commands.Undo();
    EXPECT_FLOAT_EQ(ColliderOn(crate).Friction, 0.2f);
}

TEST_F(ColliderAuthoringTest, ABodysSectionOffersItsMotionQuality)
{
    const EntityId crate = Crate();
    ASSERT_EQ(Inspector->Act("components", "add", "collider"), PropertyEditResult::Applied);
    ASSERT_EQ(Inspector->CommitEdit("collider:motion", "Dynamic"), PropertyEditResult::Applied);

    const std::vector<PropertyNode> rows = Inspector->Nodes();
    const PropertyNode* quality = Find(rows, "RigidBody/motion_quality");
    ASSERT_NE(quality, nullptr);
    EXPECT_EQ(quality->Value, "swept");
    ASSERT_EQ(Inspector->CommitEdit("RigidBody/motion_quality", "discrete"), PropertyEditResult::Applied);
    EXPECT_EQ(Entities().TryGet<RigidBody>(crate)->MotionQuality, BodyMotionQuality::Discrete);
}

TEST_F(ColliderAuthoringTest, AColliderOffersEveryLoadedProfileAndEachEditIsAStep)
{
    std::string refusal;
    const std::vector<std::string> world{ "World" };
    const std::vector<std::string> character{ "Character" };
    ASSERT_TRUE(Entities().AddResource<CollisionProfiles>().AddProfile("Player Clip", world, character, refusal));
    const EntityId crate = Crate();
    ASSERT_EQ(Inspector->Act("components", "add", "collider"), PropertyEditResult::Applied);

    const std::vector<PropertyNode> rows = Inspector->Nodes();
    const PropertyNode* profile = Find(rows, "collider:profile");
    ASSERT_NE(profile, nullptr);
    EXPECT_EQ(profile->Value, "None");
    EXPECT_EQ(profile->Descriptor.Choices,
              (std::vector<std::string>{ "None", "World", "Prop", "Character", "Shot", "Sight", "Debris", "Player Clip" }));

    EXPECT_EQ(Inspector->CommitEdit("collider:profile", "Glass"), PropertyEditResult::Refused);
    ASSERT_EQ(Inspector->CommitEdit("collider:profile", "Player Clip"), PropertyEditResult::Applied);
    EXPECT_EQ(ColliderOn(crate).Profile, CollisionProfilesOf(Entities()).Find("Player Clip"));
    EXPECT_EQ(Find(Inspector->Nodes(), "collider:profile")->Value, "Player Clip");
    Workspace.Commands.Undo();
    EXPECT_FALSE(ColliderOn(crate).Profile.IsValid());
}

TEST_F(ColliderAuthoringTest, ACharacterOffersEveryLoadedProfile)
{
    const EntityId body = Crate();
    Entities().AddComponent<CharacterController>(body, CharacterController{});
    const std::vector<PropertyNode> rows = Inspector->Nodes();
    const PropertyNode* profile = Find(rows, "CharacterController/profile");
    ASSERT_NE(profile, nullptr);
    EXPECT_EQ(profile->Descriptor.Choices,
              (std::vector<std::string>{ "None", "World", "Prop", "Character", "Shot", "Sight", "Debris" }));
    ASSERT_EQ(Inspector->CommitEdit("CharacterController/profile", "Prop"), PropertyEditResult::Applied);
    EXPECT_EQ(Entities().TryGet<CharacterController>(body)->Profile, CollisionProfilesOf(Entities()).Find("Prop"));
}
