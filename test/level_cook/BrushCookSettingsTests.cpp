// What a brush asks of the cook besides its shape (BrushCookSettings): which
// brushes it cleans with, what it collides as, and whether the game draws it.
// (docs/editor/level-design.md, "Cleanup and collision")

#include "brush/BrushOps.h"
#include "document/BrushComponents.h"
#include "document/BrushCookInput.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "scene_source/Json5Parser.h"
#include "scene_source/Json5Writer.h"

#include <core/logging/LoggingProvider.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace
{
    double Area(const CookBrushGeometry& brush)
    {
        double area = 0.0;
        for (const CookFace& face : brush.Faces)
            for (std::size_t i = 0; i + 2 < face.Triangles.size(); i += 3)
            {
                const Vec3d a = face.Triangles[i].Position;
                area += (face.Triangles[i + 1].Position - a).Cross(face.Triangles[i + 2].Position - a).Magnitude() * 0.5;
            }
        return area;
    }

    std::size_t Triangles(const CookBrushGeometry& brush)
    {
        std::size_t count = 0;
        for (const CookFace& face : brush.Faces)
            count += face.Triangles.size() / 3;
        return count;
    }

    // Six times the volume enclosed: positive when every triangle faces outward.
    double SignedVolume6(const CookBrushGeometry& brush)
    {
        double volume = 0.0;
        for (const CookFace& face : brush.Faces)
            for (std::size_t i = 0; i + 2 < face.Triangles.size(); i += 3)
                volume += face.Triangles[i].Position.Dot(
                    face.Triangles[i + 1].Position.Cross(face.Triangles[i + 2].Position));
        return volume;
    }

    // Closed: every directed edge is met once the other way round.
    bool Closed(const CookBrushGeometry& brush)
    {
        std::map<std::tuple<float, float, float, float, float, float>, int> edges;
        for (const CookFace& face : brush.Faces)
            for (std::size_t i = 0; i + 2 < face.Triangles.size(); i += 3)
                for (std::size_t e = 0; e < 3; ++e)
                {
                    const Vec3d a = face.Triangles[i + e].Position;
                    const Vec3d b = face.Triangles[i + (e + 1) % 3].Position;
                    ++edges[{ a.X, a.Y, a.Z, b.X, b.Y, b.Z }];
                    --edges[{ b.X, b.Y, b.Z, a.X, a.Y, a.Z }];
                }
        return std::ranges::all_of(edges, [](const auto& edge) { return edge.second == 0; });
    }

    bool SameBytes(const std::vector<CookBrushGeometry>& a, const std::vector<CookBrushGeometry>& b)
    {
        if (a.size() != b.size())
            return false;
        for (std::size_t i = 0; i < a.size(); ++i)
        {
            if (a[i].Faces.size() != b[i].Faces.size())
                return false;
            for (std::size_t f = 0; f < a[i].Faces.size(); ++f)
            {
                const CookFace& x = a[i].Faces[f];
                const CookFace& y = b[i].Faces[f];
                if (x.Material.Path != y.Material.Path || x.Triangles.size() != y.Triangles.size()
                    || std::memcmp(x.Triangles.data(), y.Triangles.data(),
                                   x.Triangles.size() * sizeof(StaticMeshVertex)) != 0)
                    return false;
            }
        }
        return true;
    }

    class BrushCookSettingsTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { RegisterDocumentSerializers(); }

        void SetUp() override
        {
            Document.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
        }

        EntityId Box(Vec3d center, Vec3d half = { 1, 1, 1 }, const char* material = nullptr)
        {
            BrushMesh mesh = BrushOps::MakeBox(half);
            if (material != nullptr)
                for (BrushFace& face : mesh.Faces)
                    face.Material.Material = AssetRef{ AssetType::Material, material };
            return Scene.CreateBrushFromMesh(Transform3f::Translation(center), std::move(mesh));
        }

        EntityId Floor() { return Box({ 0, -1, 0 }, { 4, 1, 4 }); }

        void Set(EntityId brush, BrushCookSettings settings)
        {
            World& world = Scene.GetRegistry().Components;
            if (BrushCookSettings* held = world.TryGet<BrushCookSettings>(brush))
                *held = settings;
            else
                world.AddComponent(brush, settings);
        }

        static BrushCookSettings Cleanup(BrushCleanup cleanup, CleanupGroupId group = {})
        {
            BrushCookSettings settings;
            settings.Cleanup = cleanup;
            settings.Group = group;
            return settings;
        }

        static BrushCookSettings Collision(BrushCollision collision, bool visible = true)
        {
            BrushCookSettings settings;
            settings.Collision = collision;
            settings.VisibleInGame = visible;
            return settings;
        }

        CleanupGroupId AddGroup(bool trimsAgainstMain)
        {
            CleanupGroups groups = Document.GetCleanupGroups();
            const CleanupGroupId id = groups.NextId();
            groups.Groups.push_back(CleanupGroup{ id, groups.UnusedName(), trimsAgainstMain });
            Document.SetCleanupGroups(std::move(groups));
            return id;
        }

        // Every cleanup step on; everything is opaque.
        CookBrushStreams Cook(std::vector<CookBrushNote>* notes = nullptr, bool clean = true)
        {
            Scene.RefreshDerivedTransforms();
            const CookBrushCleanupInput cleanup{ {}, [](const AssetRef&) { return FaceSight{ true, false }; } };
            return CollectCookBrushes(Document, nullptr, 45.0f, 0.25f, BrushEvaluationPolicy::Cook(), nullptr,
                                      clean ? &cleanup : nullptr, notes);
        }

        LoggingProvider Logging;
        EditorDocument  Document{ Logging };
        EditorScene&    Scene = Document.GetScene();
    };
}

TEST_F(BrushCookSettingsTest, ALevelOfDefaultsIsCleanedOnceAndASettingAtItsDefaultChangesNothing)
{
    Floor();
    const EntityId step = Box({ 0.5f, 1, 0 });
    Box({ 1.5f, 1.5f, 0 }, { 1, 1.5f, 1 });
    const CookBrushStreams plain = Cook();
    EXPECT_FALSE(plain.Collision.has_value()) << "collision is the render stream: one cleanup";

    Set(step, BrushCookSettings{});
    const CookBrushStreams defaulted = Cook();
    EXPECT_FALSE(defaulted.Collision.has_value());
    EXPECT_TRUE(SameBytes(plain.Render, defaulted.Render));
}

TEST_F(BrushCookSettingsTest, DetailStepsCleanEachOtherAndFitTheMainFloorWhichStaysWhole)
{
    Floor();
    const EntityId low = Box({ 0, 1, 0 });
    const EntityId high = Box({ 1, 1.5f, 0 }, { 1, 1.5f, 1 });
    const std::vector<CookBrushGeometry> main = Cook().Render;
    ASSERT_EQ(main.size(), 3u);
    EXPECT_GT(Triangles(main[0]), 12u) << "as Main, the steps cut up the floor";

    Set(low, Cleanup(BrushCleanup::Detail));
    Set(high, Cleanup(BrushCleanup::Detail));
    const std::vector<CookBrushGeometry> detail = Cook().Render;
    ASSERT_EQ(detail.size(), 3u);
    EXPECT_EQ(Triangles(detail[0]), 12u) << "the floor is whole";
    // An L of area 8 and outline 12, 2 deep, without its 3 x 2 bottom on the floor:
    // no face buried between the steps.
    EXPECT_NEAR(Area(detail[1]) + Area(detail[2]), 2 * 8.0 + 12 * 2.0 - 3 * 2.0, 1e-3);
}

TEST_F(BrushCookSettingsTest, AGroupThatDoesNotTrimLeavesMainAloneAndIsLeftAloneButCleansItself)
{
    Floor();
    const CleanupGroupId group = AddGroup(false);
    const EntityId a = Box({ 0, 1, 0 });
    const EntityId b = Box({ 1, 1, 0 });
    Set(a, Cleanup(BrushCleanup::Group, group));
    Set(b, Cleanup(BrushCleanup::Group, group));
    const std::vector<CookBrushGeometry> cooked = Cook().Render;
    ASSERT_EQ(cooked.size(), 3u);
    EXPECT_EQ(Triangles(cooked[0]), 12u) << "Main loses nothing to the group";
    // [-1, 2] x [0, 2] x [-1, 1], its bottom kept: Main never trims it.
    EXPECT_NEAR(Area(cooked[1]) + Area(cooked[2]), 2.0 * (3 * 2 + 3 * 2 + 2 * 2), 1e-3);
}

TEST_F(BrushCookSettingsTest, AGroupThatTrimsFitsMainAsDetailDoes)
{
    Floor();
    const EntityId box = Box({ 0, 1, 0 });
    Set(box, Cleanup(BrushCleanup::Group, AddGroup(true)));
    const std::vector<CookBrushGeometry> cooked = Cook().Render;
    ASSERT_EQ(cooked.size(), 2u);
    EXPECT_EQ(Triangles(cooked[0]), 12u);
    EXPECT_NEAR(Area(cooked[1]), 24.0 - 4.0, 1e-3) << "its bottom on the floor is gone";
}

TEST_F(BrushCookSettingsTest, DifferentGroupsNeverTouch)
{
    const CleanupGroupId one = AddGroup(true);
    const CleanupGroupId two = AddGroup(true);
    for (const auto& [first, second] : { std::pair{ Cleanup(BrushCleanup::Group, one), Cleanup(BrushCleanup::Group, two) },
                                         std::pair{ Cleanup(BrushCleanup::Detail), Cleanup(BrushCleanup::Group, one) } })
    {
        Scene.Clear();
        const EntityId a = Box({ 0, 0, 0 });
        const EntityId b = Box({ 1, 0, 0 });
        Set(a, first);
        Set(b, second);
        const std::vector<CookBrushGeometry> cooked = Cook().Render;
        ASSERT_EQ(cooked.size(), 2u);
        EXPECT_NEAR(Area(cooked[0]) + Area(cooked[1]), 2 * 24.0, 1e-3);
    }
}

TEST_F(BrushCookSettingsTest, NoneCooksExactlyAsDrawnAndTouchesNobody)
{
    Floor();
    const EntityId sunk = Box({ 0.3f, 0, 0.2f });
    Set(sunk, Cleanup(BrushCleanup::None));
    const std::vector<CookBrushGeometry> cleaned = Cook().Render;
    const std::vector<CookBrushGeometry> authored = Cook(nullptr, false).Render;
    ASSERT_EQ(cleaned.size(), 2u);
    EXPECT_EQ(Triangles(cleaned[0]), 12u) << "the floor keeps its top under the box";
    EXPECT_TRUE(SameBytes({ cleaned[1] }, { authored[1] })) << "the box is what was drawn, buried half and all";
}

TEST_F(BrushCookSettingsTest, ABoxCollidesAsTwelveOutwardTrianglesInTheBrushesOwnFrame)
{
    // A wedge, turned: its box is the box of its own frame, not the world's.
    BrushMesh wedge = BrushOps::MakeBox({ 2, 1, 1 });
    for (BrushVertex& v : wedge.Vertices)
        if (v.Position.Y > 0 && v.Position.X > 0)
            v.Position.Y = -0.5f;
    for (BrushFace& face : wedge.Faces)
        face.Normal = BrushComputeFaceNormal(wedge, face);
    Transform3f placed = Transform3f::Translation({ 3, 2, 1 });
    placed.Rotation = Quatf::FromAxisAngle(Vec3d{ 0, 1, 0 }, 0.6f);
    const EntityId brush = Scene.CreateBrushFromMesh(placed, std::move(wedge));
    Set(brush, Collision(BrushCollision::Box));

    const CookBrushStreams streams = Cook();
    ASSERT_EQ(streams.Render.size(), 1u);
    ASSERT_TRUE(streams.Collision.has_value());
    ASSERT_EQ(streams.Collision->size(), 1u) << "the box alone: the brush no longer collides as drawn";
    const CookBrushGeometry& box = streams.Collision->front();
    EXPECT_EQ(Triangles(box), 12u);
    EXPECT_TRUE(Closed(box));
    EXPECT_NEAR(SignedVolume6(box) / 6.0, 4.0 * 2.0 * 2.0, 1e-3);
}

TEST_F(BrushCookSettingsTest, ABoxOrHullIsMadeOfWhatMostOfItsBrushIs)
{
    constexpr const char* kMetal = "asset://materials/metal.smat";
    for (const BrushCollision shape : { BrushCollision::Box, BrushCollision::Hull })
    {
        BrushMesh slab = BrushOps::MakeBox({ 2, 0.1f, 2 });
        for (BrushFace& face : slab.Faces)
            if (std::abs(face.Normal.Y) > 0.5f)
                face.Material.Material = AssetRef{ AssetType::Material, kMetal };
        const EntityId brush = Scene.CreateBrushFromMesh(Transform3f::Identity(), std::move(slab));
        Set(brush, Collision(shape));
        const CookBrushStreams streams = Cook();
        ASSERT_TRUE(streams.Collision.has_value());
        ASSERT_EQ(streams.Collision->size(), 1u);
        for (const CookFace& face : streams.Collision->front().Faces)
            EXPECT_EQ(face.Material.Path, kMetal) << "its four thin sides are not";
        Scene.DestroyEntity(brush);
    }
}

TEST_F(BrushCookSettingsTest, AHullRampsOverAStaircaseOfPieces)
{
    ArrayModifier steps;
    steps.Placement = ArrayPlacement::ConstantOffset;
    steps.Count = 3;
    steps.Offset = { 1, 1, 0 };
    BrushModifier array;
    array.Params = steps;
    const EntityId stairs =
        Scene.CreateBrushFromMesh(Transform3f::Identity(), BrushOps::MakeBox({ 0.5f, 0.5f, 1 }), { array });
    Set(stairs, Collision(BrushCollision::Hull));

    const CookBrushStreams streams = Cook();
    EXPECT_FALSE(streams.Render.empty()) << "the steps are drawn as they are";
    ASSERT_TRUE(streams.Collision.has_value());
    ASSERT_EQ(streams.Collision->size(), 1u);
    const CookBrushGeometry& hull = streams.Collision->front();
    EXPECT_TRUE(Closed(hull));
    EXPECT_GT(SignedVolume6(hull) / 6.0, 3 * 2.0) << "more than the steps: the ramp over them";
    std::vector<Vec3d> corners;
    for (const CookFace& face : hull.Faces)
        for (const StaticMeshVertex& v : face.Triangles)
            corners.push_back(v.Position);
    EXPECT_NEAR(std::ranges::max(corners, {}, &Vec3d::Y).Y, 2.5f, 1e-5f);
    EXPECT_NEAR(std::ranges::min(corners, {}, &Vec3d::Y).Y, -0.5f, 1e-5f);
}

TEST_F(BrushCookSettingsTest, FlushBoxesAndHullsLoseTheFacesBetweenThemAndCutNothingDrawn)
{
    for (const BrushCollision shape : { BrushCollision::Box, BrushCollision::Hull })
    {
        Scene.Clear();
        Floor();
        Set(Box({ 0, 1, 0 }), Collision(shape));
        Set(Box({ 2, 1, 0 }), Collision(shape));
        const CookBrushStreams streams = Cook();
        ASSERT_TRUE(streams.Collision.has_value());
        ASSERT_EQ(streams.Collision->size(), 3u);
        EXPECT_NEAR(Area((*streams.Collision)[0]), 2 * 64.0 + 4 * 16.0, 1e-3) << "the floor is whole";
        EXPECT_NEAR(Area((*streams.Collision)[1]) + Area((*streams.Collision)[2]), 2 * 24.0 - 2 * 4.0, 1e-3);
    }
}

TEST_F(BrushCookSettingsTest, GlassHidesNothingYetBlocksLikeAnyWall)
{
    Box({ 0, 0, 0 }, { 1, 1, 1 }, "asset://materials/glass.smat");
    Box({ 2, 0, 0 });
    Scene.RefreshDerivedTransforms();
    const CookBrushCleanupInput cleanup{ {}, [](const AssetRef& material) {
                                            return FaceSight{ !material.Path.ends_with("glass.smat"), false };
                                        } };
    const CookBrushStreams streams = CollectCookBrushes(Document, nullptr, 45.0f, 0.25f, BrushEvaluationPolicy::Cook(),
                                                        nullptr, &cleanup);
    ASSERT_EQ(streams.Render.size(), 2u);
    EXPECT_NEAR(Area(streams.Render[0]) + Area(streams.Render[1]), 2 * 24.0, 1e-3) << "seen through the glass";
    ASSERT_TRUE(streams.Collision.has_value());
    ASSERT_EQ(streams.Collision->size(), 2u);
    EXPECT_NEAR(Area((*streams.Collision)[0]) + Area((*streams.Collision)[1]), 2 * 24.0 - 2 * 4.0, 1e-3);
}

TEST_F(BrushCookSettingsTest, NoCollisionStillDrawsAndAnInvisibleBrushStillCollides)
{
    Floor();
    const EntityId ghost = Box({ 0, 1, 0 });
    const EntityId clip = Box({ 3, 1, 0 });
    Set(ghost, Collision(BrushCollision::None));
    Set(clip, Collision(BrushCollision::AsDrawn, false));
    const CookBrushStreams streams = Cook();
    ASSERT_EQ(streams.Render.size(), 2u) << "the floor and the brush that does not collide";
    ASSERT_TRUE(streams.Collision.has_value());
    ASSERT_EQ(streams.Collision->size(), 2u) << "the floor and the clip brush";
    EXPECT_NEAR(streams.Render[1].WorldBounds.Center().X, 0.0f, 1e-4f);
    EXPECT_NEAR(streams.Collision->back().WorldBounds.Center().X, 3.0f, 1e-4f);
}

TEST_F(BrushCookSettingsTest, ABoxOrHullOnARoomCollidesAsDrawnAndSaysSo)
{
    for (const BrushCollision shape : { BrushCollision::Box, BrushCollision::Hull })
    {
        Scene.Clear();
        const EntityId room = Scene.CreateBrushFromMesh(Transform3f::Identity(),
                                                        BrushOps::FlipAllFaces(BrushOps::MakeBox({ 4, 2, 4 })));
        Set(room, Collision(shape));
        std::vector<CookBrushNote> notes;
        const CookBrushStreams streams = Cook(&notes);
        ASSERT_EQ(notes.size(), 1u);
        EXPECT_EQ(notes.front().What, CookBrushNote::Kind::ShapeAsDrawn);
        EXPECT_EQ(notes.front().Entity, room);
        EXPECT_FALSE(streams.Collision.has_value()) << "it collides as it is drawn";
    }
}

TEST_F(BrushCookSettingsTest, ABrushNeitherDrawnNorCollidingCooksToNothingAndSaysSo)
{
    Floor();
    const EntityId nothing = Box({ 0, 1, 0 });
    Set(nothing, Collision(BrushCollision::None, false));
    std::vector<CookBrushNote> notes;
    const CookBrushStreams streams = Cook(&notes);
    ASSERT_EQ(notes.size(), 1u);
    EXPECT_EQ(notes.front().What, CookBrushNote::Kind::Unseen);
    EXPECT_EQ(streams.Render.size(), 1u);
    EXPECT_FALSE(streams.Collision.has_value());
}

// A brush that does not collide as drawn cuts nothing from the collision of
// the brushes around it: the floor under it stays whole.
TEST_F(BrushCookSettingsTest, ABrushNotCollidingAsDrawnLeavesItsNeighboursCollisionWhole)
{
    constexpr double kWholeFloor = 2 * 8 * 8 + 4 * 8 * 2;
    for (const BrushCollision shape : { BrushCollision::None, BrushCollision::Box })
    {
        Scene.Clear();
        Floor();
        Set(Box({ 0.25f, 1, 0.25f }), Collision(shape));
        const CookBrushStreams streams = Cook();
        ASSERT_TRUE(streams.Collision.has_value());
        EXPECT_NEAR(Area(streams.Collision->front()), kWholeFloor, 1e-3) << "every face of the floor collides";
        EXPECT_NEAR(Area(streams.Render.front()), kWholeFloor - 4.0, 1e-3) << "though it is drawn cut";
    }
}

TEST_F(BrushCookSettingsTest, AnOldDetailTagLoadsAsDetailCleanupAndSavesAsTheNewSetting)
{
    const EntityId pillar = Box({ 0, 1, 0 });
    Set(pillar, Cleanup(BrushCleanup::Detail));
    // The same level as an older Kyusu wrote it: the Detail tag in place of brush_cook.
    std::optional<Json5Value> root = Json5Parse(Document.ToSceneText());
    ASSERT_TRUE(root.has_value());
    bool swapped = false;
    for (Json5Value& entity : root->FindMutable("entities")->Elements)
        if (Json5Value* components = entity.FindMutable("components"))
            for (Json5Value::Member& member : components->Members)
                if (member.first == "brush_cook")
                {
                    member = { "detail", Json5Value::MakeObject() };
                    swapped = true;
                }
    ASSERT_TRUE(swapped);
    const std::string old = Json5Write(*root);

    EditorDocument loaded(Logging);
    ASSERT_TRUE(loaded.LoadFromSceneText(old));
    const World& world = loaded.GetScene().GetRegistry().Components;
    std::size_t detail = 0;
    for (const EntityId entity : loaded.GetScene().GetAllEntities())
        if (const BrushCookSettings* settings = world.TryGetIfRegistered<BrushCookSettings>(entity))
            detail += settings->Cleanup == BrushCleanup::Detail ? 1 : 0;
    EXPECT_EQ(detail, 1u);
    const std::string saved = loaded.ToSceneText();
    EXPECT_NE(saved.find("brush_cook"), std::string::npos);
    EXPECT_EQ(saved.find("detail: {}"), std::string::npos) << saved;
}

TEST_F(BrushCookSettingsTest, CleanupGroupsSaveAndLoadWithTheLevel)
{
    const CleanupGroupId trims = AddGroup(true);
    const CleanupGroupId apart = AddGroup(false);
    Set(Box({ 0, 0, 0 }), Cleanup(BrushCleanup::Group, apart));
    EditorDocument loaded(Logging);
    ASSERT_TRUE(loaded.LoadFromSceneText(Document.ToSceneText()));
    EXPECT_EQ(loaded.GetCleanupGroups(), Document.GetCleanupGroups());
    ASSERT_NE(loaded.GetCleanupGroups().Find(trims), nullptr);
    EXPECT_TRUE(loaded.GetCleanupGroups().Find(trims)->TrimsAgainstMain);
    const World& world = loaded.GetScene().GetRegistry().Components;
    for (const EntityId entity : loaded.GetScene().GetAllEntities())
    {
        if (const BrushCookSettings* settings = world.TryGetIfRegistered<BrushCookSettings>(entity))
        {
            EXPECT_EQ(settings->Group, apart);
        }
    }
}

TEST_F(BrushCookSettingsTest, ABrushNamingAMissingGroupCleansAsMainAndSaysSo)
{
    const EntityId box = Box({ 0, 0, 0 });
    Set(box, Cleanup(BrushCleanup::Group, CleanupGroupId{ 42 }));
    std::vector<CookBrushNote> notes;
    (void)Cook(&notes);
    ASSERT_EQ(notes.size(), 1u);
    EXPECT_EQ(notes.front().What, CookBrushNote::Kind::UnknownGroup);
}

// What a brush that is not drawn does is the collision stream's business; the
// drawn stream alone says what is seen.
TEST_F(BrushCookSettingsTest, AnInvisibleClipBrushOverAWallOfAnotherMaterialIsNotDrawnTwice)
{
    Box({ 0, 0, 0 }, { 1, 1, 1 }, "asset://materials/brick.smat");
    Set(Box({ 1, 0, 0 }), Collision(BrushCollision::AsDrawn, false));
    std::vector<CookBrushNote> notes;
    const CookBrushStreams streams = Cook(&notes);
    EXPECT_TRUE(notes.empty());
    ASSERT_EQ(streams.Render.size(), 1u);
    ASSERT_TRUE(streams.Collision.has_value());
    EXPECT_EQ(streams.Collision->size(), 2u);
}

TEST_F(BrushCookSettingsTest, AnInvisibleSurfaceInsideASolidIsNotReportedAsBuried)
{
    Box({ 0, 0, 0 }, { 4, 4, 4 });
    Set(Scene.CreateBrushFromMesh(Transform3f::Identity(), BrushOps::FlipAllFaces(BrushOps::MakeBox({ 2, 2, 2 }))),
        Collision(BrushCollision::AsDrawn, false));
    std::vector<CookBrushNote> notes;
    (void)Cook(&notes);
    EXPECT_TRUE(notes.empty());
}

TEST_F(BrushCookSettingsTest, ALevelListingAGroupNamedLikeACleanupChoiceDoesNotLoad)
{
    AddGroup(true);
    CleanupGroups groups = Document.GetCleanupGroups();
    groups.Groups.front().Name = "Main";
    Document.SetCleanupGroups(std::move(groups));

    EditorDocument loaded(Logging);
    std::string error;
    EXPECT_FALSE(loaded.LoadFromSceneText(Document.ToSceneText(), &error));
    EXPECT_NE(error.find("cleanup_groups"), std::string::npos) << error;
}

TEST_F(BrushCookSettingsTest, AFailedLoadLeavesNoGroupsBehind)
{
    AddGroup(true);
    EXPECT_FALSE(Document.LoadFromSceneText("this is not a scene {"));
    EXPECT_TRUE(Document.GetCleanupGroups().Groups.empty());
}
