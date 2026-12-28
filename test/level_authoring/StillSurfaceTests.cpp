// What Kyusu draws into the pictures of a level's rooms: what the game would show standing still, and nothing else.

#include "DecalViewFixture.h"

#include "document/BrushComponents.h"

#include <physics/components/RigidBody.h>
#include <render/ReflectionFaceCamera.h>
#include <render/RenderQueue.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace
{
class StillSurfaceTest : public DecalViewTest
{
protected:
    // The hashes of the blocks of brushes and of placed meshes, each in a fixed order.
    using Contents = std::array<std::vector<std::uint64_t>, 2>;

    static std::vector<std::uint64_t> SortedContentOf(const StillSurfaces& surfaces)
    {
        std::vector<std::uint64_t> content;
        for (const ReflectedPart& part : surfaces.Parts())
            content.push_back(part.Content);
        std::ranges::sort(content);
        return content;
    }

    Contents StillAfterAFrame()
    {
        BuildView();
        const SceneRenderQueueBuilder::StillView still = View.StillOnes();
        return { SortedContentOf(still.Brushes), SortedContentOf(still.Placed) };
    }

    World& Components() { return Document.GetScene().GetRegistry().Components; }

    static constexpr std::size_t kBrushes = 0;
    static constexpr std::size_t kPlaced = 1;
};
} // namespace

TEST_F(StillSurfaceTest, AnUnchangedLevelIsTheSameEveryFrame)
{
    Wall();
    Panel(Facing({ 0, 0, 1 }));
    PlaceDecal(Facing({}));
    const Contents first = StillAfterAFrame();
    EXPECT_FALSE(first[kBrushes].empty());
    EXPECT_FALSE(first[kPlaced].empty());
    EXPECT_EQ(StillAfterAFrame(), first);
}

TEST_F(StillSurfaceTest, MovingABrushOrAMeshChangesItAndMovingItBackRestoresIt)
{
    const EntityId wall = Wall();
    const EntityId panel = Panel(Facing({ 0, 0, 1 }));
    const Contents first = StillAfterAFrame();
    for (const auto& [entity, list] : { std::pair{ wall, kBrushes }, std::pair{ panel, kPlaced } })
    {
        const Transform3f stood = *Document.GetScene().TryGetLocalTransform(entity);
        Transform3f moved = stood;
        moved.Position += Vec3d(0.5f, 0, 0);
        Document.GetScene().SetTransform(entity, moved);
        EXPECT_NE(StillAfterAFrame()[list], first[list]);
        Document.GetScene().SetTransform(entity, stood);
        EXPECT_EQ(StillAfterAFrame()[list], first[list]);
    }
}

TEST_F(StillSurfaceTest, RepaintingOrReshapingABrushChangesIt)
{
    const EntityId wall = Wall();
    const Contents plain = StillAfterAFrame();
    WriteText("materials/red.smat", R"({ "version": 2, "base_color_factor": [1, 0, 0, 1] })");
    ScanContent();
    BrushMesh painted = BrushOps::MakeBox({ 4, 4, 1 });
    painted.Faces[0].Material.Material = AssetRef{ AssetType::Material, "asset://materials/red.smat" };
    Document.GetScene().SetBrushMesh(wall, painted);
    const Contents red = StillAfterAFrame();
    EXPECT_NE(red[kBrushes], plain[kBrushes]);

    BrushMesh narrower = BrushOps::MakeBox({ 3, 4, 1 });
    narrower.Faces[0].Material = painted.Faces[0].Material;
    Document.GetScene().SetBrushMesh(wall, narrower);
    EXPECT_NE(StillAfterAFrame()[kBrushes], red[kBrushes]);
}

TEST_F(StillSurfaceTest, ABrushTheGameDoesNotShowIsLeftOut)
{
    const EntityId wall = Wall();
    PlaceDecal(Facing({}));
    ASSERT_FALSE(StillAfterAFrame()[kBrushes].empty());
    BrushCookSettings unseen;
    unseen.VisibleInGame = false;
    Components().AddComponent(wall, unseen);
    EXPECT_TRUE(StillAfterAFrame()[kBrushes].empty()) << "nor is the decal on it";
}

TEST_F(StillSurfaceTest, AMeshThatPhysicsMovesIsLeftOutWithTheDecalsOnIt)
{
    const EntityId panel = Panel(Facing({}));
    const Contents bare = StillAfterAFrame();
    PlaceDecal(Transform3f::Translation({ 0.25f, 0.25f, 0 }), Decal{ .Size = { 0.2f, 0.2f } }, kSticker, panel);
    ASSERT_NE(StillAfterAFrame()[kPlaced], bare[kPlaced]);
    Components().AddComponent(panel, RigidBody{ .Motion = BodyMotion::Dynamic });
    EXPECT_TRUE(StillAfterAFrame()[kPlaced].empty());
}

TEST_F(StillSurfaceTest, AMeshThatTakesNoPartInBakedLightIsLeftOut)
{
    const EntityId panel = Panel(Facing({}));
    ASSERT_FALSE(StillAfterAFrame()[kPlaced].empty());
    Components().TryGet<StaticMeshComponent>(panel)->AffectsBakedLighting = false;
    EXPECT_TRUE(StillAfterAFrame()[kPlaced].empty());
}

TEST_F(StillSurfaceTest, WhatBlendsIsLeftOut)
{
    WriteText("materials/glass.smat", R"({ "version": 2, "alpha_mode": "blend" })");
    const EntityId panel = Panel(Facing({}));
    const std::array glass{ Material({ AssetType::Material, "asset://materials/glass.smat" }) };
    Components().TryGet<StaticMeshComponent>(panel)->Materials = DecalLevelTest::Assets.MaterialSets.Acquire(glass);
    EXPECT_TRUE(StillAfterAFrame()[kPlaced].empty());
    EXPECT_FALSE(View.MeshQueue().Transparent().empty());
}

TEST_F(StillSurfaceTest, TheCompiledViewIsPicturedByItsCookedMeshes)
{
    Wall();
    const Contents edited = StillAfterAFrame();
    View.SetLightmapPreview({ .CookedScenePath = Cook().Result.CookedScenePath });
    View.SetLightmapPreviewEnabled(true);
    const Contents compiled = StillAfterAFrame();
    EXPECT_TRUE(compiled[kBrushes].empty());
    EXPECT_FALSE(compiled[kPlaced].empty());

    View.SetLightmapPreviewEnabled(false);
    EXPECT_EQ(StillAfterAFrame(), edited);
}

TEST_F(StillSurfaceTest, WhatStandsInOneBlockIsOnePartWithTheBoundsOfAll)
{
    const float across = StillSurfaces::kBlockMetres;
    Box({ 4, 4, 4 });
    Box({ 12, 4, 4 });
    Box({ across + 4, 4, 4 });
    Box({ -4, 4, 4 });
    BuildView();
    const std::span<const ReflectedPart> parts = View.StillOnes().Brushes.Parts();
    EXPECT_EQ(parts.size(), 3u);
    EXPECT_EQ(std::ranges::count(parts, Aabb3d({ 3, 3, 3 }, { 13, 5, 5 }), &ReflectedPart::Bounds), 1);
}

TEST_F(StillSurfaceTest, AFaceOfThePictureHoldsWhatItLooksAtByItsDistance)
{
    Wall();
    BuildView();
    const StillSurfaces& brushes = View.StillOnes().Brushes;
    std::size_t facesThatSeeIt = 0;
    for (std::uint32_t face = 0; face < 6; ++face)
    {
        const CameraRenderData camera = ReflectionFaceCamera(kOnWall + Vec3d(0, 0, 10), face);
        RenderQueue queue;
        brushes.AppendInView(camera, queue);
        facesThatSeeIt += queue.Opaque().empty() ? 0 : 1;
        for (const RenderQueueItem& item : queue.Opaque())
            EXPECT_GT(item.CameraDepth, 9.0f);
    }
    EXPECT_EQ(facesThatSeeIt, 1u);
}
