// A mark is drawn as the surface it lies on is: at its place, clipped as it is, hidden with it, over every placed
// decal and with newer marks on top.

#include "DecalMarkScene.h"
#include "LinkedViewTestScene.h"

#include <render/PresentedWith.h>
#include <render/extract/RenderExtractionSystem.h>
#include <render/outline/OutlineFrame.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformHistory.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <vector>

namespace
{
constexpr StoragePartitionId kRoom{ 3 };
constexpr StoragePartitionId kHall{ 4 };
constexpr Vec3d kHallEnd{ 20.0f, 0.0f, 0.0f };

StoragePartitionSet Holding(std::initializer_list<StoragePartitionId> partitions)
{
    StoragePartitionSet set;
    for (const StoragePartitionId partition : partitions)
        set.Add(partition);
    return set;
}

RenderExtractCaches CachesOf(const DecalMarkScene& scene)
{
    return { .Meshes = scene.Meshes,
             .Materials = scene.Materials,
             .MaterialSets = scene.MaterialSets,
             .SkinnedMeshes = &scene.SkinnedMeshes,
             .Marks = &scene.Marks };
}

RenderQueue DrawnFrom(const DecalMarkScene& scene, const CameraRenderData& eye, const StoragePartitionSet& partitions,
                      const StraddlingMeshTable* straddling = nullptr)
{
    RenderQueue queue;
    RenderExtractionSystem extraction;
    extraction.Extract(scene.Entities, partitions, CachesOf(scene), eye, queue, 1.0, nullptr, nullptr, straddling);
    queue.Sort();
    return queue;
}

RenderQueue DrawnFromTheFront(const DecalMarkScene& scene)
{
    return DrawnFrom(scene, LinkedViewTestScene::Eye(Vec3d(0.0f, 0.0f, 8.0f), 0.0f),
                     Holding({ PersistentStoragePartition }));
}

RenderQueueItem MarkThatLanded(std::uint32_t order, std::uint32_t section = 0)
{
    RenderQueueItem item;
    item.Pass = ShaderPassId::ForwardDecal;
    item.SectionIndex = section;
    item.Mark = DrawnMarkPiece{ .Slot = order, .IndexCount = 3, .LandingOrder = order };
    return item;
}
RenderQueueItem PlacedDecal(std::int32_t order)
{
    RenderQueueItem item;
    item.Pass = ShaderPassId::ForwardDecal;
    item.DecalOrder = order;
    return item;
}
} // namespace

TEST(DecalMarkDraws, OneIsDrawnAtItsReceiversPlace)
{
    DecalMarkScene scene;
    const EntityId wall = scene.PlaceWall();
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(1.0f, 2.0f, 0.0f))));
    scene.Frame();

    const RenderQueue queue = DrawnFromTheFront(scene);
    ASSERT_EQ(queue.Opaque().size(), 1u);
    ASSERT_EQ(queue.Decals().size(), 1u);
    const RenderQueueItem& hole = queue.Decals()[0];
    EXPECT_EQ(hole.WorldMatrix, queue.Opaque()[0].WorldMatrix);
    EXPECT_NEAR((hole.WorldBounds.Center() - Vec3d(1.0f, 2.0f, 0.0f)).Magnitude(), 0.0f, 1.0e-4f);
    ASSERT_TRUE(hole.Mark.has_value());
    EXPECT_EQ(hole.Mark->Slot, scene.Marks.On(wall)[0].Slot);
    EXPECT_EQ(hole.Mark->IndexCount, scene.Marks.On(wall)[0].IndexCount);
}

TEST(DecalMarkDraws, NoneIsInARoomsPictureForReflections)
{
    DecalMarkScene scene;
    const EntityId wall = scene.PlaceWall();
    scene.Entities.TryGet<StaticMeshComponent>(wall)->AffectsBakedLighting = true;
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(1.0f, 2.0f, 0.0f))));
    scene.Frame();

    RenderQueue picture;
    RenderExtractionSystem extraction;
    extraction.ExtractStill(scene.Entities, Holding({ PersistentStoragePartition }), CachesOf(scene),
                            LinkedViewTestScene::Eye(Vec3d(0.0f, 0.0f, 8.0f), 0.0f), picture);
    EXPECT_EQ(picture.Opaque().size(), 1u);
    EXPECT_TRUE(picture.Decals().empty());
}

TEST(DecalMarkDraws, OneOutOfViewIsNotDrawnWithAReceiverThatIsInIt)
{
    DecalMarkScene scene;
    scene.PlaceWall();
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(4.5f, 0.0f, 0.0f))));
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d::Zero())));
    scene.Frame();
    const RenderQueue queue = DrawnFrom(scene, LinkedViewTestScene::Eye(Vec3d(0.0f, 0.0f, 1.0f), 0.0f),
                                        Holding({ PersistentStoragePartition }));
    ASSERT_EQ(queue.Decals().size(), 1u);
    EXPECT_NEAR(queue.Decals()[0].WorldBounds.Center().X, 0.0f, 1.0e-4f);
}

TEST(DecalMarkDraws, HidingASectionHidesItsMarksAndShowingItBringsThemBack)
{
    DecalMarkScene scene;
    MeshGeometry twoRows = DecalMarkScene::Flakes(20);
    twoRows.Sections = { { .IndexOffset = 0, .IndexCount = 30, .VertexCount = 60 },
                         { .IndexOffset = 30, .IndexCount = 30, .VertexCount = 60 } };
    const EntityId wall = scene.Place(scene.AddMesh(twoRows), Vec3d::Zero());
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(0.5f, 0.02f, 0.0f), {}, 0.05f)));
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(0.5f, 0.12f, 0.0f), {}, 0.05f)));
    scene.Frame();
    ASSERT_EQ(DrawnFromTheFront(scene).Decals().size(), 2u);

    StaticMeshComponent& drawn = *scene.Entities.TryGet<StaticMeshComponent>(wall);
    drawn.SectionMask = 0b10;
    scene.Frame();
    const RenderQueue queue = DrawnFromTheFront(scene);
    ASSERT_EQ(queue.Decals().size(), 1u);
    EXPECT_EQ(queue.Decals()[0].SectionIndex, 1u);

    drawn.SectionMask = 0b11;
    scene.Frame();
    EXPECT_EQ(DrawnFromTheFront(scene).Decals().size(), 2u);
}

TEST(DecalMarkDraws, ACrateHalfWayThroughAPortalShowsEachHoleOnBothHalvesCutWhereTheyAre)
{
    DecalMarkScene scene;
    scene.Entities.RegisterComponent<RelocationSerial>();
    scene.Entities.RegisterComponent<PresentedWith>();
    // End A at the origin, its front toward -Z; what goes behind it comes out in front of B, in the hall.
    const ResolvedLink link =
        LinkedViewTestScene::Link(7, LinkedViewTestScene::Aperture(Vec3d::Zero(), 0.0f),
                                  LinkedViewTestScene::Aperture(kHallEnd, 180.0f), kRoom, kHall);
    const EntityId crate =
        scene.Place(scene.AddMesh(DecalMarkScene::Slab(Vec3d::One())), Vec3d(0.0f, 0.0f, -0.2f), kRoom);
    WorldTransformHistory history;
    history.Previous.Position = history.Current.Position = Vec3d(0.0f, 0.0f, -0.2f);
    history.State = HistoryState::Steady;
    scene.Entities.AddComponent(crate, history);

    StraddlingMeshTable halves;
    const StoragePartitionSet both = Holding({ kRoom, kHall });
    halves.Build(scene.Entities, { &link, 1 }, both, scene.Meshes, &scene.SkinnedMeshes, 1.0);
    ASSERT_EQ(halves.Entries().size(), 1u);
    scene.Straddling.assign(halves.Entries().begin(), halves.Entries().end());
    const StraddlingMesh& half = halves.Entries()[0];

    // One struck from the room, on the near half's side, and one from the hall, on the far half's.
    const auto leaveOnSideOf = [&](const Transform3f& pose, float z) {
        const Vec3d side = Vec3d(1.0f, 0.0f, 0.0f);
        DecalMarkRequest hole = scene.HoleAt(pose.TransformPoint(Vec3d(0.5f, 0.0f, z)), crate);
        hole.Box.Rotation = pose.Rotation * Quatf::FromBasis(Vec3d(0, 0, -1), Vec3d(0, 1, 0), side);
        ASSERT_TRUE(scene.Marks.Leave(std::move(hole)));
    };
    leaveOnSideOf(half.Pose, -0.3f);
    leaveOnSideOf(half.CarriedPose, 0.4f);
    scene.Frame();
    ASSERT_EQ(scene.Marks.On(crate).size(), 2u);
    EXPECT_NEAR(scene.Marks.On(crate)[0].Bounds.Center().Z, -0.3f, 1.0e-4f);
    EXPECT_NEAR(scene.Marks.On(crate)[1].Bounds.Center().Z, 0.4f, 1.0e-4f) << "where it was struck, seen from the hall";

    const RenderQueue room =
        DrawnFrom(scene, LinkedViewTestScene::Eye(Vec3d(4.0f, 0.0f, -4.0f), 135.0f), Holding({ kRoom }), &halves);
    const RenderQueue hall = DrawnFrom(scene, LinkedViewTestScene::Eye(kHallEnd + Vec3d(0.0f, 0.0f, 8.0f), 0.0f),
                                       Holding({ kHall }), &halves);
    for (const RenderQueue* view : { &room, &hall })
    {
        ASSERT_EQ(view->Opaque().size(), 1u);
        ASSERT_EQ(view->Decals().size(), 2u);
        for (const RenderQueueItem& hole : view->Decals())
        {
            EXPECT_EQ(hole.WorldMatrix, view->Opaque()[0].WorldMatrix);
            EXPECT_TRUE(hole.ClipPlane.has_value());
            EXPECT_EQ(hole.ClipPlane, view->Opaque()[0].ClipPlane);
        }
    }
}

TEST(DecalMarkDraws, MarksLieOverPlacedDecalsAndNewerOverOlder)
{
    RenderQueue queue;
    queue.Add(MarkThatLanded(9));
    queue.Add(PlacedDecal(1000));
    queue.Add(MarkThatLanded(2, 5));
    queue.Add(PlacedDecal(-3));
    queue.Sort();
    const SortedMeshLayer decals = queue.SortedDecals();
    EXPECT_EQ(std::vector(decals.Order.begin(), decals.Order.end()), (std::vector<std::uint32_t>{ 3, 1, 2, 0 }));
}

TEST(DecalMarkDraws, NoTwoPiecesShareADraw)
{
    RenderQueue queue;
    queue.Add(MarkThatLanded(1));
    queue.Add(MarkThatLanded(2));
    queue.Add(PlacedDecal(0));
    queue.Add(PlacedDecal(0));
    queue.Sort();
    EXPECT_EQ(queue.SortedDecals().Runs.size(), 3u) << "placed ones alike still do";
}

TEST(DecalMarkDraws, AcrossTheQueuesOfAViewMarksStillLieOverPlacedDecals)
{
    RenderQueue first;
    first.Add(MarkThatLanded(4));
    first.Add(PlacedDecal(1));
    first.Sort();
    RenderQueue second;
    second.Add(PlacedDecal(7));
    second.Sort();
    const std::array queues{ first.SortedDecals(), second.SortedDecals() };
    std::vector<DecalStretch> stretches;
    std::vector<std::uint32_t> taken;
    OrderDecalsOfQueues(queues, stretches, taken);
    EXPECT_EQ(stretches, (std::vector<DecalStretch>{ { 0, 0, 1 }, { 1, 0, 1 }, { 0, 1, 1 } }));
}
