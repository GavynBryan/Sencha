// Decals as Kyusu's solid view shows them: cut from what the view draws by the cook's rules, so the two agree, and
// cut again only when something they follow from changes.

#include "DecalViewFixture.h"

#include "../support/FarPlaces.h"

#include "commands/ICommand.h"
#include "document/placement/PlacementCommand.h"
#include "document/BrushComponents.h"
#include "selection/SelectionContext.h"
#include "selection/SelectionService.h"

#include <physics/components/RigidBody.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace
{
struct DecalCorner
{
    Vec3d Position; // in the world
    Vec2d Uv;
};

struct DecalTriangle
{
    std::array<DecalCorner, 3> Corners;
    std::string Material;
    int Order = 0;
};

bool SamePlaceAndPicture(const DecalCorner& a, const DecalCorner& b)
{
    return (a.Position - b.Position).Magnitude() < 1e-3f && (a.Uv - b.Uv).Magnitude() < 1e-3f;
}

// Whichever corner either begins at.
bool SameTriangle(const DecalTriangle& a, const DecalTriangle& b)
{
    if (a.Material != b.Material || a.Order != b.Order)
        return false;
    for (std::size_t turn = 0; turn < 3; ++turn)
        if (SamePlaceAndPicture(a.Corners[0], b.Corners[turn])
            && SamePlaceAndPicture(a.Corners[1], b.Corners[(turn + 1) % 3])
            && SamePlaceAndPicture(a.Corners[2], b.Corners[(turn + 2) % 3]))
            return true;
    return false;
}

// Where the picture is at `place` on a triangle, if the triangle covers it.
std::optional<Vec2d> PictureAt(const DecalTriangle& triangle, const Vec3d& place)
{
    const auto& [a, b, c] = triangle.Corners;
    const Vec3d normal = (b.Position - a.Position).Cross(c.Position - a.Position);
    if (std::abs((place - a.Position).Dot(normal.Normalized())) > 1e-3f)
        return std::nullopt;
    const float whole = normal.Dot(normal);
    const float ofB = (place - a.Position).Cross(c.Position - a.Position).Dot(normal) / whole;
    const float ofC = (b.Position - a.Position).Cross(place - a.Position).Dot(normal) / whole;
    if (ofB < 0.0f || ofC < 0.0f || ofB + ofC > 1.0f)
        return std::nullopt;
    return a.Uv * (1.0f - ofB - ofC) + b.Uv * ofB + c.Uv * ofC;
}

bool ShowsThePictureOf(const std::vector<DecalTriangle>& shown, const DecalTriangle& cooked, const DecalCorner& at)
{
    return std::ranges::any_of(shown, [&](const DecalTriangle& triangle) {
        const std::optional<Vec2d> uv = PictureAt(triangle, at.Position);
        return uv && (*uv - at.Uv).Magnitude() < 1e-3f && triangle.Material == cooked.Material
            && triangle.Order == cooked.Order;
    });
}

// Its middle, and a place just inside each corner.
std::array<DecalCorner, 4> PlacesWithin(const DecalTriangle& triangle)
{
    const auto& [a, b, c] = triangle.Corners;
    const DecalCorner middle{ (a.Position + b.Position + c.Position) / 3.0f, (a.Uv + b.Uv + c.Uv) / 3.0f };
    const auto justInside = [&](const DecalCorner& corner) {
        return DecalCorner{ corner.Position * 0.95f + middle.Position * 0.05f, corner.Uv * 0.95f + middle.Uv * 0.05f };
    };
    return { middle, justInside(a), justInside(b), justInside(c) };
}

void AppendTriangles(const MeshGeometry& mesh, const StaticMeshSection& section, const Mat4& toWorld,
                     const std::string& material, int order, std::vector<DecalTriangle>& out)
{
    for (std::uint32_t i = 0; i < section.IndexCount; ++i)
    {
        if (i % 3 == 0)
            out.push_back({ .Corners = {}, .Material = material, .Order = order });
        const StaticMeshVertex& vertex = mesh.Vertices[mesh.Indices[section.IndexOffset + i]];
        out.back().Corners[i % 3] = { toWorld.TransformPoint(vertex.Position), vertex.Uv0 };
    }
}

class LiveDecalTest : public DecalViewTest
{
protected:
    [[nodiscard]] std::vector<DecalTriangle> ShownIn(const RenderQueue& queue) const
    {
        std::vector<DecalTriangle> shown;
        for (const RenderQueueItem& item : queue.Decals())
        {
            const MeshGeometry& mesh = Baked.at(item.Mesh.ToToken());
            AppendTriangles(mesh, mesh.Sections[item.SectionIndex], item.WorldMatrix,
                            std::string(Assets.Materials.GetName(item.Material)), item.DecalOrder, shown);
        }
        return shown;
    }

    std::vector<DecalTriangle> Shown(const PendingPlacement* pending = nullptr)
    {
        BuildView(pending);
        std::vector<DecalTriangle> shown = ShownIn(View.BrushQueue());
        const std::vector<DecalTriangle> onMeshes = ShownIn(View.MeshQueue());
        shown.insert(shown.end(), onMeshes.begin(), onMeshes.end());
        return shown;
    }

    std::vector<DecalTriangle> Cooked(const Transform3f& panel)
    {
        const CookedLevel level = Cook();
        std::vector<DecalTriangle> cooked;
        for (const CookedDecal& decal : level.Decals)
        {
            const JsonValue::Array& at =
                FindCookedComponent(*decal.Entity, "Transform")->Find("local")->Find("position")->AsArray();
            const Vec3d origin(static_cast<float>(at[0].AsNumber()), static_cast<float>(at[1].AsNumber()),
                               static_cast<float>(at[2].AsNumber()));
            const Mat4 toWorld = decal.IsOnAMesh() ? panel.ToMat4() : Mat4::MakeTranslation(origin);
            for (const StaticMeshSection& section : decal.Geometry.Sections)
                AppendTriangles(decal.Geometry, section, toWorld, decal.Materials()[section.MaterialSlot], decal.Order(),
                                cooked);
        }
        return cooked;
    }

    void DecalsAcrossACornerAndOverEachOther(BrushCleanup cleanup = BrushCleanup::None)
    {
        BrushCookSettings settings;
        settings.Cleanup = cleanup;
        for (const EntityId wall : { Wall(), SideWall() })
            Document.GetScene().GetRegistry().Components.AddComponent(wall, settings);
        PlaceDecal(IntoTheCorner(), Decal{ .Depth = 2.0f });
        PlaceDecal(Facing({ -2, 1, 0 }), Decal{ .Size = { 2, 1 }, .Order = 3 }, Poster(1));
        PlaceDecal(Facing({ -2.5f, 1, 0 }, Quatf::FromAxisAngle(Vec3d(0, 0, 1), 0.4f)));
    }

    // The compiled view of the level as it stands, loaded but not shown.
    void LoadCompiledView()
    {
        BuildView();
        View.SetLightmapPreview({ .CookedScenePath = Cook().Result.CookedScenePath });
        BuildView();
        ASSERT_TRUE(View.LightmapPreviewLoaded());
        ASSERT_FALSE(View.LightmapPreviewStale());
    }

    void ExpectShownIsCooked(const Transform3f& panel = Transform3f::Identity())
    {
        const std::vector<DecalTriangle> shown = Shown();
        const std::vector<DecalTriangle> cooked = Cooked(panel);
        EXPECT_FALSE(cooked.empty());
        EXPECT_EQ(shown.size(), cooked.size());
        for (const DecalTriangle& triangle : cooked)
            EXPECT_TRUE(std::ranges::any_of(shown, [&](const DecalTriangle& s) { return SameTriangle(s, triangle); }))
                << "nothing shown at " << triangle.Corners[0].Position;
    }
};
}

TEST_F(LiveDecalTest, WhatIsShownOnBrushesCookedAsDrawnIsWhatIsCooked)
{
    DecalsAcrossACornerAndOverEachOther();
    ExpectShownIsCooked();
}

// The cleaned walls are split into other triangles, and the one loses what the other covers.
TEST_F(LiveDecalTest, WhatIsCookedOnCleanedBrushesIsShownAtTheSamePlaces)
{
    DecalsAcrossACornerAndOverEachOther(BrushCleanup::Main);
    const std::vector<DecalTriangle> shown = Shown();
    const std::vector<DecalTriangle> cooked = Cooked(Transform3f::Identity());
    EXPECT_FALSE(cooked.empty());
    for (const DecalTriangle& triangle : cooked)
        for (const DecalCorner& at : PlacesWithin(triangle))
            EXPECT_TRUE(ShowsThePictureOf(shown, triangle, at)) << "not shown alike at " << at.Position;
}

TEST_F(LiveDecalTest, WhatIsShownOnAPlacedMeshIsWhatIsCooked)
{
    const Transform3f at{ kOnWall, far_places::TurnedDegrees(30, 20, 10), Vec3d(-3, 0.5f, 2) };
    Panel(at);
    PlaceDecal(Transform3f{ at.TransformPoint({ 0.3f, 0.3f, 0 }), at.Rotation, Vec3d::One() },
               Decal{ .Size = { 0.3f, 0.1f } });
    ExpectShownIsCooked(at);
}

TEST_F(LiveDecalTest, OneHungFromAMovingMeshIsShownOnThatAloneAsItIsCooked)
{
    Wall();
    const Transform3f at = Facing({ 0, 0, 0.05f });
    const EntityId crate = Panel(at);
    Document.GetScene().GetRegistry().Components.AddComponent(crate, RigidBody{ .Motion = BodyMotion::Dynamic });
    PlaceDecal(Transform3f::Translation({ 0.25f, 0.25f, 0 }), Decal{ .Size = { 0.2f, 0.2f } }, kSticker, crate);
    ExpectShownIsCooked(at);
    EXPECT_TRUE(View.BrushQueue().Decals().empty()) << "the wall behind it takes none";

    PlaceDecal(Facing({ 0.25f, 0.25f, 0 }), Decal{ .Size = { 0.2f, 0.2f } });
    ExpectShownIsCooked(at);
}

TEST_F(LiveDecalTest, FollowsWhateverBecomesOfItAndItsSurface)
{
    const EntityId wall = Wall();
    const EntityId decal = PlaceDecal(Facing({}));
    EditorScene& scene = Document.GetScene();
    World& world = scene.GetRegistry().Components;
    const auto shownAt = [&] {
        const std::vector<DecalTriangle> shown = Shown();
        return shown.empty() ? std::optional<float>() : std::optional(shown[0].Corners[0].Position.Z);
    };
    ASSERT_EQ(shownAt(), kOnWall.Z);

    const Transform3f stood = *scene.TryGetLocalTransform(wall);
    scene.SetTransform(wall, Transform3f::Translation(stood.Position + Vec3d(0, 0, 0.1f)));
    EXPECT_EQ(shownAt(), kOnWall.Z + 0.1f) << "the wall moved under it";
    scene.SetTransform(wall, Transform3f::Translation(stood.Position + Vec3d(0, 0, 9)));
    EXPECT_FALSE(shownAt().has_value()) << "the wall moved away";
    scene.SetTransform(wall, stood);
    EXPECT_TRUE(shownAt().has_value());

    scene.SetBrushMesh(wall, BrushOps::MakeBox({ 0.25f, 4, 1 }));
    ExpectShownIsCooked();
    scene.SetBrushMesh(wall, BrushOps::MakeBox({ 4, 4, 1 }));

    scene.SetEntityVisible(wall, false);
    EXPECT_FALSE(shownAt().has_value()) << "the wall is hidden";
    scene.SetEntityVisible(wall, true);
    BrushCookSettings unseenInGame;
    unseenInGame.VisibleInGame = false;
    world.AddComponent(wall, unseenInGame);
    EXPECT_FALSE(shownAt().has_value()) << "the game does not draw the wall";
    world.RemoveComponent<BrushCookSettings>(wall);
    scene.SetEntityVisible(decal, false);
    EXPECT_FALSE(shownAt().has_value()) << "the decal is hidden";
    scene.SetEntityVisible(decal, true);
    EXPECT_TRUE(shownAt().has_value());

    DecalOf(decal).Material = Material(kPlain);
    EXPECT_FALSE(shownAt().has_value()) << "that material is not a decal's";
    DecalOf(decal).Material = Material(kSticker);
    scene.DestroyEntity(wall);
    EXPECT_FALSE(shownAt().has_value());
    scene.DestroyEntity(decal);
    BuildView();
    EXPECT_EQ(Bakes.BakeCount(), Bakes.DestroyCount() + Bakes.RecordCount()) << "a decal's mesh was left behind";
}

TEST_F(LiveDecalTest, OnlyThoseThatChangedAreCutAgain)
{
    const EntityId wall = Wall();
    const EntityId other = Box(kOnWall + Vec3d(20, 0, -1), 0, { 4, 4, 1 });
    const EntityId farAway = Box(kOnWall + Vec3d(0, 0, 30));
    const EntityId first = PlaceDecal(Facing({ -1, 0, 0 }));
    PlaceDecal(Facing({ 1, 0, 0 }));
    PlaceDecal(Facing({ 20, 0, 0 }));
    EditorScene& scene = Document.GetScene();
    const auto move = [&](EntityId entity, Vec3d by) {
        Transform3f at = *scene.TryGetLocalTransform(entity);
        at.Position += by;
        scene.SetTransform(entity, at);
    };
    EXPECT_EQ(ClipsOfAFrame(), 3u);
    const std::size_t baked = Bakes.BakeCount();
    EXPECT_EQ(ClipsOfAFrame(), 0u) << "nothing changed";
    EXPECT_EQ(Bakes.BakeCount(), baked);

    move(first, { 0, 0.5f, 0 });
    EXPECT_EQ(ClipsOfAFrame(), 1u);
    DecalOf(first).Order = 4;
    EXPECT_EQ(ClipsOfAFrame(), 1u);
    move(farAway, { 1, 0, 0 });
    EXPECT_EQ(ClipsOfAFrame(), 0u) << "that brush has none of them";
    move(wall, { 0, 0, 0.01f });
    EXPECT_EQ(ClipsOfAFrame(), 2u);
    move(farAway, { -1, 0, -29 });
    EXPECT_EQ(ClipsOfAFrame(), 2u) << "it came into the boxes of two";
    scene.DestroyEntity(other);
    EXPECT_EQ(ClipsOfAFrame(), 0u) << "nothing is left to cut the third from";
    scene.DestroyEntity(first);
    EXPECT_EQ(ClipsOfAFrame(), 0u);
    EXPECT_FALSE(Shown().empty());
}

TEST_F(LiveDecalTest, AMeshReloadedUnderItsHandleIsCutAgainAndOneWithoutTrianglesShowsNone)
{
    Panel(Facing({}));
    PlaceDecal(Facing({ 0.25f, 0.25f, 0 }), Decal{ .Size = { 0.2f, 0.2f } });
    EXPECT_FALSE(Shown().empty());
    EXPECT_EQ(ClipsOfAFrame(), 0u);

    const MeshGeometry geometry = TriangleDrawnBySections(1);
    ASSERT_TRUE(Meshes.ReloadInPlace("asset://meshes/panel.smesh", ResidentOf(geometry), MeshTriangles(geometry)));
    EXPECT_EQ(ClipsOfAFrame(), 1u);

    Meshes.SetMaxKeptTriangleBytes(0);
    ASSERT_TRUE(Meshes.ReloadInPlace("asset://meshes/panel.smesh", ResidentOf(geometry), MeshTriangles(geometry)));
    EXPECT_TRUE(Shown().empty()) << "past decals.max_receiver_bytes the view has nothing to cut";
    EXPECT_FALSE(Cook().Decals.empty()) << "the cook reads the file";
}

TEST_F(LiveDecalTest, OrderHoldsBetweenABrushAndAPlacedMesh)
{
    Wall();
    Panel(Facing({}));
    const EntityId onBrush = PlaceDecal(Facing({ -1, 0, 0 }), Decal{ .Order = 0 });
    PlaceDecal(Transform3f::Translation({ 0.25f, 0.25f, 0 }), Decal{ .Size = { 0.2f, 0.2f }, .Order = 1 }, kSticker,
               Panels[0]);
    World& world = Document.GetScene().GetRegistry().Components;
    const auto queueOnTop = [&] {
        BuildView();
        const SortedMeshLayer queues[] = { View.BrushQueue().SortedDecals(), View.MeshQueue().SortedDecals() };
        std::vector<DecalStretch> stretches;
        std::vector<std::uint32_t> taken;
        OrderDecalsOfQueues(queues, stretches, taken);
        EXPECT_EQ(stretches.size(), 2u);
        return stretches.back().Queue;
    };
    EXPECT_EQ(queueOnTop(), 1u);
    world.TryGet<Decal>(onBrush)->Order = 2;
    EXPECT_EQ(queueOnTop(), 0u);
}

// A placement ghost, a draft and a scene's picture are each a document of their own through this builder.
TEST_F(LiveDecalTest, AScratchDocumentShowsThoseThatLieOnWhatItHolds)
{
    const EntityId forTheWall = PlaceDecal(Facing({}));
    EXPECT_TRUE(Shown().empty()) << "its wall is in the level it will be placed in";
    Panel(Facing({}));
    EXPECT_FALSE(Shown().empty());

    Document.GetScene().SetTransform(Panels[0], Facing({ 5, 0, 0 }));
    Document.GetScene().SetTransform(forTheWall, Facing({ 5, 0, 0 }));
    EXPECT_EQ(ClipsOfAFrame(), 1u) << "a ghost that moves cuts its own decals each frame";
    EXPECT_FALSE(Shown().empty());
}

TEST_F(LiveDecalTest, EachPieceOfAMirroredAndArrayedBrushShowsItAsCooked)
{
    const EntityId brush = Box(kOnWall + Vec3d(-0.6f, 0, -1), 0, { 0.5f, 0.5f, 1 });
    MirrorModifier mirror;
    mirror.Source = MirrorPlaneSource::Custom;
    mirror.CustomPlane = Plane::FromNormalAndDistance({ 0, 1, 0 }, -1.0f);
    ArrayModifier array;
    array.Placement = ArrayPlacement::ConstantOffset;
    array.Count = 2;
    array.Offset = { 1.2f, 0, 0 };
    Document.GetScene().SetBrushModifiers(brush,
                                          { BrushModifier{ .Params = mirror }, BrushModifier{ .Params = array } });
    PlaceDecal(Facing({}), Decal{ .Size = { 8, 8 } });

    ExpectShownIsCooked();
    float area = 0.0f;
    for (const DecalTriangle& triangle : Shown())
    {
        const auto& [a, b, c] = triangle.Corners;
        area += (b.Position - a.Position).Cross(c.Position - a.Position).Magnitude() * 0.5f;
    }
    EXPECT_NEAR(area, 4.0f, 1e-3f) << "a face of 1 m a side on each of the four pieces";
}

// Both levels give their entities the same ids.
TEST_F(LiveDecalTest, ABuilderGivenAnotherDocumentAndThenTheFirstShowsEachOnesOwn)
{
    Wall();
    PlaceDecal(Facing({}));
    EditorDocument other{ Logging };
    other.SetDefaultMaterial(kPlain);
    const Vec3d away{ 20, 0, 0 };
    other.GetScene().CreateBrush(kOnWall + away - Vec3d(0, 0, 1), { 4, 4, 1 });
    const EntityId there = other.GetScene().CreateEntity(Facing(away), "Decal");
    other.GetScene().GetRegistry().Components.AddComponent(there, Decal{ .Material = Material(kSticker) });
    other.GetScene().RefreshDerivedTransforms();

    ExpectShownIsCooked();
    View.Build(other);
    const std::vector<DecalTriangle> shownThere = ShownIn(View.BrushQueue());
    ASSERT_FALSE(shownThere.empty());
    for (const DecalTriangle& triangle : shownThere)
        EXPECT_GT(triangle.Corners[0].Position.X, kOnWall.X + 10.0f);
    ExpectShownIsCooked();
    EXPECT_EQ(Bakes.BakeCount(), Bakes.DestroyCount() + Bakes.RecordCount() + 1) << "a decal's mesh was left behind";
}

TEST_F(LiveDecalTest, HangingADecalElsewhereWithoutMovingItMakesTheCompiledViewStale)
{
    Wall();
    const EntityId panel = Panel(Facing({}));
    const EntityId decal = PlaceDecal(Facing({ 0.25f, 0.25f, 0 }), Decal{ .Size = { 0.2f, 0.2f } });
    LoadCompiledView();
    const DecalBox stood = VisibleDecalsOf(Document)[0].Box;
    ASSERT_TRUE(Document.GetScene().SetParent(decal, panel));
    Document.GetScene().SetTransform(decal, Transform3f::Translation({ 0.25f, 0.25f, 0 }));
    BuildView();
    ASSERT_EQ(VisibleDecalsOf(Document)[0].Box, stood);
    EXPECT_TRUE(View.LightmapPreviewStale());
}

TEST_F(LiveDecalTest, MakingTheMeshADecalHangsFromDynamicMakesTheCompiledViewStale)
{
    Wall();
    const EntityId panel = Panel(Facing({}));
    PlaceDecal(Facing({ 0.25f, 0.25f, 0 }), Decal{ .Size = { 0.2f, 0.2f } }, kSticker, panel);
    LoadCompiledView();
    Document.GetScene().GetRegistry().Components.AddComponent(panel, RigidBody{ .Motion = BodyMotion::Dynamic });
    BuildView();
    EXPECT_TRUE(View.LightmapPreviewStale());
}

TEST_F(LiveDecalTest, LeavingTheCompiledViewOfALevelWithoutBrushesShowsNothingOfIt)
{
    Panel(Facing({}));
    LoadCompiledView();
    View.SetLightmapPreviewEnabled(true);
    BuildView();
    ASSERT_FALSE(View.BrushQueue().Opaque().empty());
    View.SetLightmapPreviewEnabled(false);
    BuildView();
    EXPECT_TRUE(View.BrushQueue().Opaque().empty());
}

TEST_F(LiveDecalTest, OneAboutToBePlacedIsShownWithoutMakingTheCompiledViewStale)
{
    Wall();
    PlaceDecal(Facing({}));
    LoadCompiledView();
    PendingPlacement pending{ .Subject = { .Key = "decal", .HeldAssetPath = kSticker.Path },
                              .Placement = Facing({ 2, 0, 0 }) };
    const std::size_t placed = ShownIn(View.BrushQueue()).size();
    View.Build(Document, nullptr, &pending);
    EXPECT_GT(ShownIn(View.BrushQueue()).size(), placed);
    EXPECT_FALSE(View.LightmapPreviewStale());

    pending.Refusal = "no";
    View.Build(Document, nullptr, &pending);
    EXPECT_EQ(ShownIn(View.BrushQueue()).size(), placed) << "one refused is not shown";
}

TEST_F(LiveDecalTest, OneAboutToBePlacedOnAMovingMeshIsShownOnThatAloneAsItWillLie)
{
    Document.SetAssetEnvironment(DecalLevelTest::Assets);
    Wall();
    const EntityId crate = Panel(Facing({ 0, 0, 0.05f }));
    Document.GetScene().GetRegistry().Components.AddComponent(crate, RigidBody{ .Motion = BodyMotion::Dynamic });
    const PendingPlacement pending{ .Subject = { .Key = "decal", .HeldAssetPath = kSticker.Path },
                                    .LandedOn = crate,
                                    .Placement = Facing({ 0.25f, 0.25f, 0.05f }) };
    const std::vector<DecalTriangle> before = Shown(&pending);
    ASSERT_FALSE(before.empty());
    EXPECT_TRUE(View.BrushQueue().Decals().empty()) << "the wall behind it takes none";

    ASSERT_EQ(PlacementRefusal(pending.Subject, crate, Document), "");
    SelectionContext selected;
    SelectionService selection{ selected };
    MakePlacementCommand(pending, Document, selection)->Execute();
    const std::vector<DecalTriangle> placed = Shown();
    ASSERT_EQ(placed.size(), before.size());
    for (std::size_t i = 0; i < placed.size(); ++i)
        EXPECT_TRUE(SameTriangle(placed[i], before[i]));
}
