// Placing, dropping and resizing decals through the views, as a pointer does it.

#include "LinkPrefabs.h"
#include "RoomOfSurfaces.h"
#include "ShownDecals.h"
#include "ViewGestureFixture.h"
#include "../support/LooseContent.h"

#include "authoring/ComponentPropertySource.h"
#include "document/DecalAuthoring.h"
#include "document/DecalComponent.h"
#include "document/DecalPlacement.h"
#include "overlay/PlacementMarks.h"
#include "properties/PropertyEditSession.h"
#include "workspace/MaterialDrop.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <math/Angle.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <render/StaticMeshComponent.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace
{
const AssetRef kPlain{ AssetType::Material, "asset://materials/plain.smat" };
const AssetRef kSticker{ AssetType::Material, "asset://materials/sticker.smat" };
const Vec3d kOnWall(0.0f, 2.0f, -4.0f);
const Vec3d kOnFloor(0.0f, 0.0f, -1.0f);
const Vec3d kNotADoubleClick(0.2f, 0.0f, 0.0f); // far enough from the last click, and snapped to the same spot

// A base, so that the level lets go of its materials before they go.
class DecalMaterials
{
protected:
    DecalMaterials()
        : Root(std::filesystem::temp_directory_path()
               / std::format("sencha_decal_placing_{}", reinterpret_cast<std::uintptr_t>(this)))
    {
        std::filesystem::create_directories(Root / "materials");
        std::ofstream(Root / "materials/plain.smat") << R"({ "version": 2 })";
        std::ofstream(Root / "materials/sticker.smat") << R"({ "version": 2, "alpha_mode": "decal" })";
        (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
    }
    ~DecalMaterials()
    {
        std::error_code ignored;
        std::filesystem::remove_all(Root, ignored);
    }

    std::filesystem::path Root;
    LoggingProvider AssetLogging;
    RuntimeAssets Assets{ AssetLogging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{} };
};

class DecalPlacingTest : protected DecalMaterials, public ViewGestureTest
{
protected:
    DecalPlacingTest() : ViewGestureTest(ViewportOrientation::Perspective) {}

    void SetUp() override
    {
        ViewGestureTest::SetUp();
        Workspace.World.SetAssetEnvironment(Assets);
        Workspace.ActiveDocument().SetDefaultMaterial(kPlain);
        BuildRoom(Scene(), *Workspace.Layout.Find(View));
        ASSERT_TRUE(Tools().Activate("place"));
        Choose("Decal");
        Workspace.Resources.SetActive(kSticker);
    }

    [[nodiscard]] ToolRegistry& Tools() { return *Workspace.Interaction.Tools; }
    [[nodiscard]] std::string Hint() { return Tools().GetActiveTool()->Hint(Tools().GetContext()); }

    void Choose(std::string_view kind)
    {
        ITool& place = *Tools().GetActiveTool();
        const auto kinds = place.GetVariants();
        const auto found = std::ranges::find(kinds, kind, &ITool::Variant::Label);
        ASSERT_NE(found, kinds.end()) << kind;
        place.SelectVariant(Tools().GetContext(), static_cast<std::size_t>(found - kinds.begin()));
    }

    // As the next frame does, so that what was done stands in the world.
    void NextFrame() { Scene().RefreshDerivedTransforms(); }

    void Click(Vec3d world)
    {
        Move(world);
        Press(world);
        Release(world);
        NextFrame();
    }

    // The decal selected, which a placement leaves so.
    [[nodiscard]] EntityId Selected() { return Workspace.Selection.GetPrimarySelection().Entity; }
    [[nodiscard]] Decal& DecalOf(EntityId entity) { return *Scene().GetRegistry().Components.TryGet<Decal>(entity); }
    [[nodiscard]] Transform3f PoseOf(EntityId entity) { return *Scene().TryGetLocalTransform(entity); }
    [[nodiscard]] Transform3f StandsAt(EntityId entity)
    {
        NextFrame();
        return *Scene().TryGetWorldTransform(entity);
    }
    [[nodiscard]] std::vector<DecalPlacement> Placed()
    {
        NextFrame();
        return VisibleDecalsOf(Workspace.ActiveDocument());
    }

    // The box about the pictures the solid view shows; empty when it shows none.
    [[nodiscard]] Aabb3d ShownPictures()
    {
        NextFrame();
        return Shown.Bounds(Workspace.ActiveDocument(), Session().Pending());
    }

    // Takes hold of the selected decal's handle at `from` in its own frame, and drags it `along` in the world.
    void DragHandle(Vec3d from, Vec3d along)
    {
        const Vec3d handle = StandsAt(Selected()).TransformPoint(from);
        Move(handle);
        Press(handle);
        ASSERT_TRUE(Workspace.Interaction.Interactions.IsActive()) << "no handle there";
        Move(handle + along);
    }

    // The middle of the picture's right edge for `side` 1, and of its left for -1.
    [[nodiscard]] Vec3d EdgeOf(EntityId entity, float side)
    {
        const DecalBox box = DecalBoxOf(DecalOf(entity), StandsAt(entity));
        return box.Center + box.Rotation.RotateVector(Vec3d::Right()) * (side * box.Size.X * 0.5f);
    }

    // A turned crate of uneven scale before the wall, solid and with a body of `motion`.
    EntityId AddCrate(BodyMotion motion)
    {
        Transform3f pose = Transform3f::Translation(Vec3d(0.0f, 1.0f, 0.0f));
        pose.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(20.0f));
        pose.Scale = Vec3d(2.0f, 1.0f, 0.5f);
        const EntityId crate = Scene().CreateEntity(pose, "Crate");
        World& world = Scene().GetRegistry().Components;
        world.AddComponent(crate, Collider{ CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)) });
        world.AddComponent(crate, RigidBody{ .Motion = motion });
        NextFrame();
        return crate;
    }
    void GiveMesh(EntityId entity) { Scene().GetRegistry().Components.AddComponent(entity, StaticMeshComponent{}); }

    bool Drop(Vec3d at) { return DropMaterial(Workspace, *Workspace.Layout.Find(View), PixelOf(at), kSticker); }

    ShownDecals Shown{ Assets, AssetLogging };
};

const Vec3d kOnCrate(0.0f, 1.0f, 0.25f);

void ExpectLiesOn(const Transform3f& placement, Vec3d normal, Vec3d pictureTop, const char* what)
{
    ExpectNear(placement.Rotation.RotateVector(Vec3d(0, 0, 1)), normal, what);
    ExpectNear(placement.Rotation.RotateVector(Vec3d::Up()), pictureTop, what);
}
} // namespace

TEST_F(DecalPlacingTest, ItLiesOnFloorWallAndCeilingAsItWasShown)
{
    for (const RoomSurface& surface : kRoomSurfaces)
        for (const Vec3d& at : surface.Across)
        {
            Move(at);
            ASSERT_NE(Session().Pending(), nullptr) << surface.Name;
            const Transform3f shown = Session().Pending()->Placement;
            ExpectNear(shown.Position, at, surface.Name);
            ExpectLiesOn(shown, surface.Normal, surface.Facing, surface.Name);
            Click(at);
            EXPECT_TRUE(SameBits(PoseOf(Selected()), shown)) << surface.Name;
        }
}

TEST_F(DecalPlacingTest, ItLiesOnASlope)
{
    const Quatf lean = Quatf::FromAxisAngle(Vec3d::Forward(), ToRadians(30.0f));
    const Vec3d normal = lean.RotateVector(Vec3d::Up());
    Transform3f pose = Transform3f::Translation(Vec3d(0.0f, 1.0f, 0.0f));
    pose.Rotation = lean;
    Scene().SetTransform(AddBrush(Vec3d{}, Vec3d(2.0f, 0.5f, 2.0f)), pose);
    NextFrame();
    Move(pose.Position + normal * 0.5f);
    ASSERT_NE(Session().Pending(), nullptr);
    ExpectLiesOn(Session().Pending()->Placement, normal, Vec3d::Forward(), "slope");
}

TEST_F(DecalPlacingTest, DraggingTurnsThePictureOnTheWall)
{
    const Vec3d toward = kOnWall + Vec3d::Right() * 1.5f;
    Move(kOnWall);
    Press(kOnWall);
    Move(toward);
    ASSERT_EQ(Session().Phase(), PlacementPhase::Turning);
    const Transform3f shown = Session().Pending()->Placement;
    ExpectLiesOn(shown, Vec3d::Backward(), Vec3d::Right(), "turned");
    Release(toward);
    EXPECT_TRUE(SameBits(PoseOf(Selected()), shown));
}

TEST_F(DecalPlacingTest, ItIsPlacedWithTheMaterialInHandAsOneStep)
{
    Click(kOnWall);
    const EntityId entity = Selected();
    ASSERT_TRUE(entity.IsValid());
    EXPECT_EQ(Assets.Materials.GetName(DecalOf(entity).Material), kSticker.Path);
    const std::vector<DecalPlacement> placed = Placed();
    ASSERT_EQ(placed.size(), 1u);
    const PersistentEntityId identity = Scene().PersistentIdOf(entity);

    Commands.Undo();
    EXPECT_FALSE(Commands.CanUndo()) << "placing was more than one step";
    EXPECT_TRUE(Placed().empty());
    Commands.Redo();
    ASSERT_EQ(Placed().size(), 1u);
    EXPECT_EQ(Scene().PersistentIdOf(Selected()), identity);
    EXPECT_EQ(Placed()[0].Box, placed[0].Box);
    EXPECT_EQ(Assets.Materials.GetName(Placed()[0].Material), kSticker.Path);
}

TEST_F(DecalPlacingTest, WithoutADecalMaterialInHandItSaysWhyItWillNotPlace)
{
    const auto expectRefused = [&](const AssetRef& inHand, Vec3d at, const std::string& hint) {
        Move(at);
        Workspace.Resources.SetActive(inHand);
        EXPECT_EQ(Hint(), hint);
        EXPECT_FALSE(ShownPictures().IsValid()) << hint;
        Click(at);
        EXPECT_FALSE(Commands.CanUndo()) << hint;
    };
    expectRefused(AssetRef{ AssetType::Material, "" }, kOnWall, "Can't place this: pick a decal material first");
    expectRefused(kPlain, kOnFloor,
                  "Can't place this: plain is not a decal material; pick one whose alpha mode is Decal");

    Move(kOnWall);
    Workspace.Resources.SetActive(kSticker);
    EXPECT_EQ(Hint(), "Click to place a Decal, or drag to turn it") << "one taken up while pointing serves at once";
}

TEST_F(DecalPlacingTest, OverTheBareGridNothingIsPendingAndTheHintAsksForASurface)
{
    const Vec3d pastTheRoom(-12.0f, 0.0f, -4.0f);
    Workspace.Layout.Find(View)->Camera.Position = Vec3d(-12.0f, 2.0f, 6.0f);
    Move(pastTheRoom);
    EXPECT_EQ(Session().Pending(), nullptr);
    EXPECT_EQ(Hint(), "Point at a surface to place a Decal");
    Choose("Point Light");
    Move(pastTheRoom);
    EXPECT_NE(Session().Pending(), nullptr) << "a light stands on the grid";
}

TEST_F(DecalPlacingTest, FollowingTheSurfaceIsNoChoiceForADecal)
{
    const auto offersAlign = [&] {
        const std::vector<PropertyNode> parameters = Tools().GetActiveTool()->Parameters(Tools().GetContext());
        return std::ranges::find(parameters, "align_to_surface", &PropertyNode::Key) != parameters.end();
    };
    const auto align = [&] {
        return Tools().GetActiveTool()->SetParameter(Tools().GetContext(), "align_to_surface", "false");
    };
    EXPECT_FALSE(offersAlign());
    EXPECT_EQ(align(), PropertyEditResult::Gone);
    Choose("Point Light");
    EXPECT_TRUE(offersAlign());
    EXPECT_EQ(align(), PropertyEditResult::Applied);
}

TEST_F(DecalPlacingTest, ChangingToADecalWhilePointingWaitsForASurface)
{
    Choose("Point Light");
    Move(kOnWall);
    ASSERT_NE(Session().Pending(), nullptr);
    Choose("Decal");
    EXPECT_EQ(Session().Pending(), nullptr) << "the light's upright spot is no way for a decal to lie";
    Choose("Point Light");
    Move(kOnWall);
    Choose("Spot Light");
    EXPECT_NE(Session().Pending(), nullptr);
}

TEST_F(DecalPlacingTest, ItsPictureIsOnTheWallBeforeTheClickAndGoneWithThePlacement)
{
    const std::pair<const char*, std::function<void()>> endings[] = {
        { "escape from a press", [&] { Press(kOnWall); Escape(); } },
        { "another tool", [&] { ASSERT_TRUE(Tools().Activate("select")); } },
        { "off the view", [&] { Move(Vec2d(-50.0f, -50.0f), ViewportId{}); } },
        { "a rebuilt editing stack", [&] { Workspace.ResetInteractionState(); } },
    };
    for (const auto& [name, end] : endings)
    {
        ASSERT_TRUE(Tools().Activate("place"));
        Move(kOnWall);
        const Aabb3d shown = ShownPictures();
        ASSERT_TRUE(shown.IsValid()) << name;
        ExpectNear(shown.Center(), kOnWall, name);
        ExpectNear(shown.HalfExtent(), Vec3d(0.5f, 0.5f, 0.0f), name);
        EXPECT_TRUE(Placed().empty()) << "it is in the document";
        EXPECT_FALSE(Workspace.ActiveDocument().IsDirty());
        end();
        EXPECT_FALSE(ShownPictures().IsValid()) << name;
    }
}

TEST_F(DecalPlacingTest, LosingFocusMidTurnPlacesNothingAndTheTurnedPictureGoes)
{
    Move(kOnWall);
    Press(kOnWall);
    Move(kOnWall + Vec3d(1.5f, 1.5f, 0.0f));
    ASSERT_GT(ShownPictures().HalfExtent().X, 0.6f) << "the picture did not turn";
    (void)Router.Route(FocusLostEvent{});
    Move(Vec2d(-50.0f, -50.0f), ViewportId{});
    EXPECT_FALSE(ShownPictures().IsValid());
    EXPECT_FALSE(Commands.CanUndo());
}

TEST_F(DecalPlacingTest, OpeningAnotherWorldTakesThePictureWithIt)
{
    Move(kOnWall);
    ASSERT_TRUE(ShownPictures().IsValid());
    Workspace.World.NewWorld("Elsewhere");
    EXPECT_EQ(Session().Pending(), nullptr);
    EXPECT_FALSE(ShownPictures().IsValid());
}

TEST_F(DecalPlacingTest, EachNewOneLiesOverThoseItOverlaps)
{
    Click(kOnWall);
    EXPECT_EQ(DecalOf(Selected()).Order, 0);
    Click(kOnWall + kNotADoubleClick);
    ASSERT_EQ(Placed().size(), 2u);
    EXPECT_EQ(Placed()[0].Box, Placed()[1].Box);
    EXPECT_EQ(DecalOf(Selected()).Order, 1);
    DecalOf(Selected()).Order = 5;
    Click(kOnWall);
    EXPECT_EQ(DecalOf(Selected()).Order, 6);
    Click(kOnFloor);
    EXPECT_EQ(DecalOf(Selected()).Order, 0) << "it overlaps none there";
}

TEST_F(DecalPlacingTest, ADroppedDecalMaterialIsPlacedOnTheSurfaceUnderItAsOneStep)
{
    ASSERT_TRUE(Tools().Activate("select"));
    Workspace.Resources.SetActive(kPlain);
    ASSERT_TRUE(DropMaterial(Workspace, *Workspace.Layout.Find(View), PixelOf(kOnWall), kSticker));
    const std::vector<DecalPlacement> placed = Placed();
    ASSERT_EQ(placed.size(), 1u);
    ExpectLiesOn(PoseOf(Selected()), Vec3d::Backward(), Vec3d::Up(), "dropped");
    ExpectNear(placed[0].Box.Center, kOnWall);
    EXPECT_EQ(Workspace.Resources.Active(AssetType::Material).Path, kSticker.Path);

    Commands.Undo();
    EXPECT_FALSE(Commands.CanUndo());
    EXPECT_TRUE(Placed().empty());
    Commands.Redo();
    ASSERT_EQ(Placed().size(), 1u);
    EXPECT_EQ(Placed()[0].Box, placed[0].Box);
}

TEST_F(DecalPlacingTest, OnWhatPhysicsMovesItIsPlacedAsItsChildAsOneStep)
{
    const EntityId crate = AddCrate(BodyMotion::Dynamic);
    GiveMesh(crate);
    Move(kOnCrate);
    ASSERT_NE(Session().Pending(), nullptr);
    const Transform3f shown = Session().Pending()->Placement;
    ASSERT_GT(shown.Position.Z, 0.1f) << "it is not on the crate";
    Click(kOnCrate);

    const auto expectHangsWhereShown = [&] {
        ASSERT_EQ(Placed().size(), 1u);
        const EntityId decal = Placed()[0].Entity;
        EXPECT_EQ(Scene().GetParent(decal), crate);
        EXPECT_EQ(Placed()[0].OnlyOnMesh, crate);
        const Transform3f stands = StandsAt(decal);
        ExpectNear(stands.Position, shown.Position);
        ExpectNear(stands.Scale, Vec3d::One());
        ExpectLiesOn(stands, shown.Rotation.RotateVector(Vec3d(0, 0, 1)), Vec3d::Up(), "on the crate");
    };
    expectHangsWhereShown();
    Commands.Undo();
    EXPECT_FALSE(Commands.CanUndo()) << "placing was more than one step";
    EXPECT_TRUE(Placed().empty());
    Commands.Redo();
    expectHangsWhereShown();
}

TEST_F(DecalPlacingTest, OneDroppedOnWhatPhysicsMovesHangsFromItAndOnWhatStandsStillFromNothing)
{
    ASSERT_TRUE(Tools().Activate("select"));
    const EntityId crate = AddCrate(BodyMotion::Kinematic);
    GiveMesh(crate);
    ASSERT_TRUE(Drop(kOnCrate));
    EXPECT_EQ(Scene().GetParent(Selected()), crate);

    Scene().GetRegistry().Components.TryGet<RigidBody>(crate)->Motion = BodyMotion::Static;
    ASSERT_TRUE(Drop(kOnCrate));
    EXPECT_FALSE(Scene().GetParent(Selected()).IsValid());

    const EntityId wall = Scene().GetAllEntities()[2];
    Scene().GetRegistry().Components.AddComponent(wall, RigidBody{ .Motion = BodyMotion::Dynamic });
    ASSERT_TRUE(Drop(kOnWall + Vec3d::Up()));
    EXPECT_FALSE(Scene().GetParent(Selected()).IsValid()) << "a brush is part of the level";
}

TEST_F(DecalPlacingTest, OneOnACrateOfAPrefabStillHangsFromItWhenTheLevelIsOpenedAgain)
{
    LinkPrefabs prefabs;
    const std::string source = prefabs.Write("crate", CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)));
    Workspace.ActiveDocument().SetContentRoots({ prefabs.Root });
    ASSERT_TRUE(Workspace.ActiveDocument()
                    .PlaceSceneInstance(source, Transform3f::Translation(Vec3d(0.0f, 1.0f, 0.0f)))
                    .IsValid());
    const auto crateIn = [](const EditorScene& scene) {
        const auto found = std::ranges::find_if(scene.GetAllEntities(), [&](EntityId entity) {
            return scene.GetRegistry().Components.HasComponent<RigidBody>(entity);
        });
        return found != scene.GetAllEntities().end() ? *found : EntityId{};
    };
    const EntityId crate = crateIn(Scene());
    ASSERT_TRUE(crate.IsValid());
    GiveMesh(crate);
    NextFrame();
    Click(Vec3d(0.0f, 1.0f, 0.5f));
    ASSERT_EQ(Placed().size(), 1u);
    EXPECT_EQ(Placed()[0].OnlyOnMesh, crate);

    EditorDocument opened(AssetLogging);
    opened.SetAssetEnvironment(Assets);
    opened.SetContentRoots({ prefabs.Root });
    ASSERT_TRUE(opened.LoadFromSceneText(Workspace.ActiveDocument().ToSceneText()));
    opened.GetScene().RefreshDerivedTransforms();
    const std::vector<DecalPlacement> decals = VisibleDecalsOf(opened);
    ASSERT_EQ(decals.size(), 1u);
    EXPECT_EQ(opened.GetScene().GetParent(decals[0].Entity), crateIn(opened.GetScene()));
    ExpectNear(decals[0].Box.Center, Placed()[0].Box.Center);
}

TEST_F(DecalPlacingTest, OnAMovingThingWithoutAMeshItSaysWhyAndPlacesNothing)
{
    (void)AddCrate(BodyMotion::Dynamic);
    Move(kOnWall + Vec3d::Up());
    EXPECT_EQ(Hint(), "Click to place a Decal, or drag to turn it");
    Move(kOnCrate);
    EXPECT_EQ(Hint(), "Can't place this: physics moves this, and it has no mesh for a picture to lie on");
    EXPECT_FALSE(ShownPictures().IsValid());
    Click(kOnCrate);
    EXPECT_FALSE(Drop(kOnCrate));
    EXPECT_FALSE(Commands.CanUndo());
    Move(kOnWall + Vec3d::Up());
    EXPECT_TRUE(ShownPictures().IsValid()) << "the wall takes one again";
}

TEST_F(DecalPlacingTest, ADropPassesThroughAHiddenOrALockedWall)
{
    const EntityId wall = Scene().GetAllEntities()[2];
    Scene().SetEntityVisible(wall, false);
    EXPECT_FALSE(Drop(kOnWall));
    Scene().SetEntityVisible(wall, true);
    Scene().SetEntityLocked(wall, true);
    EXPECT_FALSE(Drop(kOnWall));
    EXPECT_FALSE(Commands.CanUndo());
    Scene().SetEntityLocked(wall, false);
    EXPECT_TRUE(Drop(kOnWall));
}

TEST(DecalSizeFor, KeepsThePicturesProportionsWithItsLongerSideAMetre)
{
    EXPECT_EQ(DecalSizeFor({ .Width = 1024, .Height = 512 }), Vec2d(1.0f, 0.5f));
    EXPECT_EQ(DecalSizeFor({ .Width = 128, .Height = 512 }), Vec2d(0.25f, 1.0f));
    EXPECT_EQ(DecalSizeFor({ .Width = 64, .Height = 64 }), Vec2d(1.0f, 1.0f));
    EXPECT_EQ(DecalSizeFor({}), Vec2d(1.0f, 1.0f)) << "its pixels are not known";
}

TEST_F(DecalPlacingTest, AnyOtherDroppedMaterialCoversTheFace)
{
    const auto facesOf = [&](const std::string& material) {
        std::ptrdiff_t faces = 0;
        for (const EntityId entity : Scene().GetAllEntities())
            if (const BrushMesh* mesh = Scene().TryGetBrushMesh(entity))
                faces += std::ranges::count(mesh->Faces, material,
                                            [](const BrushFace& face) { return face.Material.Material.Path; });
        return faces;
    };
    const AssetRef other{ AssetType::Material, "asset://materials/other.smat" };
    ASSERT_EQ(facesOf(other.Path), 0);
    ASSERT_TRUE(DropMaterial(Workspace, *Workspace.Layout.Find(View), PixelOf(kOnWall), other));
    EXPECT_EQ(facesOf(other.Path), 1);
    EXPECT_TRUE(Placed().empty());
    Commands.Undo();
    EXPECT_EQ(facesOf(other.Path), 0);
    EXPECT_FALSE(Commands.CanUndo());
}

TEST_F(DecalPlacingTest, ADraggedEdgeMovesAndTheOppositeOneStays)
{
    struct Case
    {
        Vec3d At;
        float Turn;
        Vec3d Scale;
    };
    for (const auto& [at, turn, scale] : { Case{ kOnWall, 0.0f, Vec3d::One() },
                                           Case{ kOnWall + Vec3d::Right(), 35.0f, Vec3d::One() },
                                           Case{ kOnWall - Vec3d::Right(), -20.0f, Vec3d(2.0f, 0.5f, 1.0f) },
                                           Case{ kOnWall + Vec3d::Up(), 10.0f, Vec3d(-1.5f, 1.0f, 1.0f) } })
    {
        SCOPED_TRACE(std::format("turned {} and scaled {} by {}", turn, scale.X, scale.Y));
        ASSERT_TRUE(Tools().Activate("place"));
        Click(at);
        const EntityId entity = Selected();
        ASSERT_TRUE(entity.IsValid());
        Transform3f pose = PoseOf(entity);
        pose.Rotation = pose.Rotation * Quatf::FromAxisAngle(Vec3d(0, 0, 1), ToRadians(turn));
        pose.Scale = scale;
        Scene().SetTransform(entity, pose);
        NextFrame();
        ASSERT_TRUE(Tools().Activate("select"));
        Workspace.Grid.SnapEnabled = false;

        const Vec3d right = pose.Rotation.RotateVector(Vec3d::Right());
        const Vec3d opposite = EdgeOf(entity, -1.0f);
        const Vec3d dragged = EdgeOf(entity, 1.0f);
        DragHandle(Vec3d(std::copysign(0.5f, scale.X), 0.0f, 0.0f), right * 0.75f);
        Release(dragged + right * 0.75f);
        ASSERT_TRUE(Commands.CanUndo());
        EXPECT_LT((EdgeOf(entity, 1.0f) - (dragged + right * 0.75f)).Magnitude(), 0.01f);
        EXPECT_LT((EdgeOf(entity, -1.0f) - opposite).Magnitude(), 1e-3f);
        EXPECT_FLOAT_EQ(DecalOf(entity).Size.Y, 1.0f);
        EXPECT_FLOAT_EQ(DecalOf(entity).Depth, Decal{}.Depth);
        EXPECT_EQ(PoseOf(entity).Scale, scale);
        Scene().DestroyEntity(entity);
        Workspace.Selection.ClearSelection();
        Workspace.Grid.SnapEnabled = true;
    }
}

TEST_F(DecalPlacingTest, UnderAnUnevenOrMirroredParentTheOppositeEdgeStaysToo)
{
    Workspace.Grid.SnapEnabled = false;
    for (const auto& [at, parentScale] : { std::pair(kOnWall, Vec3d(2.0f, 1.0f, 1.0f)),
                                           std::pair(kOnWall + Vec3d::Right(), Vec3d(-1.0f, 1.0f, 1.0f)),
                                           std::pair(kOnWall - Vec3d::Right(), Vec3d(1.0f, -2.0f, 1.0f)) })
    {
        SCOPED_TRACE(std::format("parent scaled {} by {}", parentScale.X, parentScale.Y));
        ASSERT_TRUE(Tools().Activate("place"));
        Click(at);
        const EntityId entity = Selected();
        ASSERT_TRUE(entity.IsValid());
        Transform3f parentPose = Transform3f::Translation(at);
        parentPose.Scale = parentScale;
        const EntityId parent = Scene().CreateEntity(parentPose, "Parent");
        ASSERT_TRUE(Scene().SetParent(entity, parent));
        Transform3f turned = Transform3f::Identity();
        turned.Rotation = Quatf::FromAxisAngle(Vec3d(0, 0, 1), ToRadians(90.0f));
        Scene().SetTransform(entity, turned);
        NextFrame();
        ASSERT_TRUE(Tools().Activate("select"));

        const Transform3f stood = StandsAt(entity);
        const Vec3d held = stood.TransformPoint(Vec3d(-0.5f, 0.0f, 0.0f));
        const Vec3d dragged = stood.TransformPoint(Vec3d(0.5f, 0.0f, 0.0f));
        const Vec3d along = (dragged - held).Normalized() * 0.5f;
        DragHandle(Vec3d(0.5f, 0.0f, 0.0f), along);
        Release(dragged + along);
        const Transform3f stands = StandsAt(entity);
        const float half = DecalOf(entity).Size.X * 0.5f;
        EXPECT_LT((stands.TransformPoint(Vec3d(-half, 0.0f, 0.0f)) - held).Magnitude(), 1e-3f);
        EXPECT_LT((stands.TransformPoint(Vec3d(half, 0.0f, 0.0f)) - (dragged + along)).Magnitude(), 0.01f);
        Scene().DestroyEntity(entity);
        Scene().DestroyEntity(parent);
        Workspace.Selection.ClearSelection();
    }
}

TEST_F(DecalPlacingTest, EitherDepthHandleGrowsItBothWaysAboutTheSurface)
{
    Workspace.Grid.SnapEnabled = false;
    Workspace.Layout.Find(View)->Camera.Position = Vec3d(0.0f, 3.5f, 6.0f);
    const EntityId shelf = AddBrush(Vec3d(0.0f, 2.0f, 0.0f), Vec3d(1.0f, 0.02f, 1.0f));
    NextFrame();
    const float half = Decal{}.Depth * 0.5f;
    for (const float side : { 1.0f, -1.0f })
    {
        SCOPED_TRACE(side > 0.0f ? "the one in front" : "the one behind");
        ASSERT_TRUE(Tools().Activate("place"));
        Click(Vec3d(side * 0.5f, 2.02f, 0.0f));
        const EntityId entity = Selected();
        ASSERT_TRUE(entity.IsValid());
        const Transform3f pose = PoseOf(entity);
        ASSERT_TRUE(Tools().Activate("select"));
        Scene().SetEntityVisible(shelf, false);
        DragHandle(Vec3d(0.0f, 0.0f, side * half), Vec3d(0.0f, side * 0.5f, 0.0f));
        Release(pose.Position + Vec3d(0.0f, side * (half + 0.5f), 0.0f));
        EXPECT_NEAR(DecalOf(entity).Depth, 2.0f * (half + 0.5f), 0.02f);
        EXPECT_TRUE(SameBits(PoseOf(entity), pose)) << "it left the surface";
        Scene().SetEntityVisible(shelf, true);
        Scene().DestroyEntity(entity);
        Workspace.Selection.ClearSelection();
        NextFrame();
    }
}

TEST_F(DecalPlacingTest, LettingGoOfAHandleOfOneThatIsGoneIsNoStep)
{
    Click(kOnWall);
    const EntityId entity = Selected();
    ASSERT_TRUE(Tools().Activate("select"));
    Commands.Clear();
    DragHandle(Vec3d(0.5f, 0.0f, 0.0f), Vec3d(1.0f, 0.0f, 0.0f));
    Scene().DestroyEntity(entity);
    Release(kOnWall + Vec3d(1.5f, 0.0f, 0.0f));
    EXPECT_FALSE(Commands.CanUndo());
}

TEST_F(DecalPlacingTest, PlacingAndResizingAreAStepEachThroughUndoAndRedo)
{
    Workspace.Grid.SnapEnabled = false;
    Click(kOnWall);
    const DecalPlacement placed = Placed()[0];
    ASSERT_TRUE(Tools().Activate("select"));
    DragHandle(Vec3d(0.0f, 0.5f, 0.0f), Vec3d(0.0f, 0.5f, 0.0f));
    Release(kOnWall + Vec3d(0.0f, 1.0f, 0.0f));
    const DecalPlacement resized = Placed()[0];
    ASSERT_NE(resized.Box, placed.Box);

    Commands.Undo();
    ASSERT_EQ(Placed().size(), 1u);
    EXPECT_EQ(Placed()[0].Box, placed.Box);
    Commands.Undo();
    EXPECT_TRUE(Placed().empty());
    EXPECT_FALSE(Commands.CanUndo());
    Commands.Redo();
    ASSERT_EQ(Placed().size(), 1u);
    EXPECT_EQ(Placed()[0].Box, placed.Box);
    Commands.Redo();
    EXPECT_EQ(Placed()[0].Box, resized.Box) << "the entity the redo made again was not found";
}

TEST_F(DecalPlacingTest, EveryInterruptionOfAResizePutsTheSizeBack)
{
    Workspace.Grid.SnapEnabled = false;
    Click(kOnWall);
    ASSERT_TRUE(Tools().Activate("select"));
    const DecalPlacement before = Placed()[0];
    for (const auto& [name, end] : { std::pair<const char*, std::function<void()>>("escape", [&] { Escape(); }),
                                     { "focus", [&] { (void)Router.Route(FocusLostEvent{}); } },
                                     { "undo", [&] { Commands.Undo(); } },
                                     { "the level closing", [&] { Workspace.CancelOpenEdits(); } } })
    {
        DragHandle(Vec3d(0.5f, 0.0f, 0.0f), Vec3d(1.0f, 0.0f, 0.0f));
        EXPECT_NE(Placed()[0].Box, before.Box) << name;
        end();
        Release(kOnWall + Vec3d(1.5f, 0.0f, 0.0f));
        ASSERT_EQ(Placed().size(), 1u) << name;
        EXPECT_EQ(Placed()[0].Box, before.Box) << name;
    }
    Commands.Undo();
    EXPECT_FALSE(Commands.CanUndo()) << "an abandoned resize left a step";
}

TEST_F(DecalPlacingTest, OneAddedInTheInspectorLiesOverThoseItOverlapsToo)
{
    Click(kOnWall);
    DecalOf(Selected()).Order = 2;
    const EntityId bare = Scene().CreateEntity(PoseOf(Selected()), "Bare");
    NextFrame();
    SelectEntity(bare);
    const IEditorComponentAdapter* adapter =
        Workspace.Affordances->Registry().Find(ResolveComponentTypeId<Decal>());
    ASSERT_NE(adapter, nullptr);
    Decal added;
    adapter->PrepareAdded({ .World = Workspace.World, .Document = Workspace.ActiveDocument(), .Scene = Scene(),
                            .Selection = Workspace.Selection, .Commands = Commands, .Entity = bare },
                          std::as_writable_bytes(std::span(&added, 1)));
    EXPECT_EQ(added.Order, 3);
}

TEST_F(DecalPlacingTest, ItFacesOutOfABrushMirroredByAScaleTypedInTheInspector)
{
    const EntityId wall = Scene().GetAllEntities()[2];
    SelectEntity(wall);
    ComponentPropertySource inspector{ Workspace.World, Workspace.Selection, Commands,
                                       Workspace.Affordances->Registry() };
    std::string scale;
    for (const PropertyNode& component : inspector.Nodes())
        for (const PropertyNode& field : component.Children)
            if (field.Descriptor.Label == "Scale")
                scale = field.Key;
    PropertyEditSession edit;
    ASSERT_TRUE(edit.Begin(inspector, scale));
    ASSERT_EQ(edit.Commit("-1, 1, 1"), PropertyEditResult::Applied);
    ASSERT_EQ(PoseOf(wall).Scale.X, -1.0f);
    NextFrame();

    Move(kOnWall);
    ASSERT_NE(Session().Pending(), nullptr);
    ExpectLiesOn(Session().Pending()->Placement, Vec3d::Backward(), Vec3d::Up(), "mirrored");
    EXPECT_TRUE(ShownPictures().IsValid());
}

TEST_F(DecalPlacingTest, ItsMarksLieAcrossTheWallAndPointToThePicturesTop)
{
    Move(kOnWall);
    EditorOverlayState& overlay = Workspace.Interaction.Overlay;
    AppendPlacementMarks(Session(), 1.0f, overlay);
    ASSERT_GE(overlay.Placement.Strokes.size(), 3u);
    const WorldSegmentRequest& arrow = overlay.Placement.Strokes[2];
    ExpectNear((arrow.To - arrow.From).Normalized(), Vec3d::Up());
}
