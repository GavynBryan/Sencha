// A mesh standing in front of a link's end and reaching through it is drawn as two
// halves, the near one cut at the end's plane and the far one carried through and cut
// at the other end's: each view draws the halves it holds and never the whole mesh.

#include "LinkedViewTestScene.h"
#include "PosedCharacterScene.h"

#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <math/Angle.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/PresentedWith.h>
#include <render/ShadowCasterSet.h>
#include <render/SkinnedPoseFrameData.h>
#include <render/StaticMeshComponent.h>
#include <render/extract/RenderExtractionSystem.h>
#include <render/extract/ShadowCasterExtractionSystem.h>
#include <render/extract/StraddlingMeshes.h>
#include <render/skinned_mesh/SkinnedMeshCache.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/RuntimeWorld.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>
#include <world/transform/TransformPropagation.h>
#include <zone/CrossingPoints.h>
#include <zone/DisplacedEntities.h>
#include <zone/RecentLinkExits.h>

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
constexpr StoragePartitionId kRoom{ 3 };
constexpr StoragePartitionId kHall{ 4 };
constexpr Vec3d kHallEnd{ 20.0f, 0.0f, 0.0f };

// End A stands in the room at the origin, its front towards -Z; end B in the hall,
// its front towards +Z. What goes behind A comes out in front of B.
struct StraddleScene
{
    LoggingProvider Logging;
    StaticMeshCache Meshes{ Logging, GpuBuffers{} };
    SkeletonCache Skeletons;
    SkinnedMeshCache SkinnedMeshes{ Logging, GpuBuffers{} };
    MaterialCache Materials;
    MaterialSetCache MaterialSets{ &Materials };
    World Entities;
    StaticMeshHandle Cube;
    SkinnedMeshHandle Body;
    MaterialSetHandle Set;
    std::vector<ResolvedLink> Links;
    StraddlingMeshTable Table;
    CameraRenderData RoomEye = LinkedViewTestScene::Eye(Vec3d{ 0.0f, 0.0f, -8.0f }, 180.0f);
    CameraRenderData HallEye = LinkedViewTestScene::Eye(kHallEnd + Vec3d{ 0.0f, 0.0f, 8.0f }, 0.0f);

    explicit StraddleScene(std::uint32_t directions = DockDirectionBoth)
    {
        Entities.RegisterComponent<LocalTransform>();
        Entities.RegisterComponent<WorldTransform>();
        Entities.RegisterComponent<Parent>();
        Entities.RegisterComponent<RelocationSerial>();
        Entities.RegisterComponent<WorldTransformHistory>();
        Entities.RegisterComponent<PresentedWith>();
        Entities.RegisterComponent<StaticMeshComponent>();
        Entities.RegisterComponent<SkinnedMeshComponent>();
        Entities.RegisterComponent<AnimPoseState>();

        GpuStaticMesh mesh;
        mesh.LocalBounds = Aabb3d(Vec3d(-0.5f, -0.5f, -0.5f), Vec3d(0.5f, 0.5f, 0.5f));
        mesh.Sections.push_back({ .IndexOffset = 0, .IndexCount = 3, .MaterialSlot = 0 });
        Cube = Meshes.Adopt("cube", mesh);
        MeshSkinning skinning;
        skinning.JointCount = 2;
        Body = SkinnedMeshes.Adopt("body", mesh, BufferHandle{}, skinning, {});
        Material casting;
        casting.CastShadows = true;
        const std::array<MaterialHandle, 1> slots{ Materials.Create(casting) };
        Set = MaterialSets.Acquire(slots);

        Links.push_back(LinkedViewTestScene::Link(7, LinkedViewTestScene::Aperture(Vec3d::Zero(), 0.0f),
                                                  LinkedViewTestScene::Aperture(kHallEnd, 180.0f), kRoom, kHall,
                                                  directions));
    }

    // A root drawn at `at`, its pose history steady there.
    EntityId Root(Vec3d at, StoragePartitionId storedIn = kRoom)
    {
        const EntityId entity = Entities.CreateEntity(storedIn);
        LocalTransform local{};
        local.Value.Position = at;
        Entities.AddComponent(entity, local);
        WorldTransform world{};
        world.Value.Position = at;
        Entities.AddComponent(entity, world);
        WorldTransformHistory history;
        history.Previous.Position = at;
        history.Current.Position = at;
        history.State = HistoryState::Steady;
        Entities.AddComponent(entity, history);
        return entity;
    }

    EntityId Child(EntityId root, Vec3d offset)
    {
        const EntityId entity = Entities.CreateEntity(Entities.GetEntityPartition(root));
        LocalTransform local{};
        local.Value.Position = offset;
        Entities.AddComponent(entity, local);
        Entities.AddComponent(entity, WorldTransform{});
        Entities.AddComponent(entity, Parent{ root });
        Entities.AddComponent(entity, PresentedWith{ root });
        PropagateTransforms(Entities);
        return entity;
    }

    void WithCube(EntityId entity)
    {
        StaticMeshComponent mesh;
        mesh.Mesh = Cube;
        mesh.Materials = Set;
        Entities.AddComponent(entity, mesh);
    }

    void WithBody(EntityId entity)
    {
        SkinnedMeshComponent mesh;
        mesh.Mesh = Body;
        mesh.Materials = Set;
        Entities.AddComponent(entity, mesh);
    }

    // In front of end A, reaching 0.3 m behind it.
    EntityId CubeThroughTheRoomEnd()
    {
        const EntityId root = Root(Vec3d{ 0.0f, 0.0f, -0.2f });
        WithCube(root);
        return root;
    }

    static StoragePartitionSet Holding(std::initializer_list<StoragePartitionId> partitions)
    {
        StoragePartitionSet set;
        for (const StoragePartitionId partition : partitions)
            set.Add(partition);
        return set;
    }

    const StraddlingMeshTable& Build(std::span<const ResolvedLink> active)
    {
        Table.Build(Entities, active, Holding({ kRoom, kHall, PersistentStoragePartition }),
                    RenderExtractCaches{ Meshes, Materials, MaterialSets, nullptr, &SkinnedMeshes, &Skeletons }, 1.0);
        return Table;
    }

    const StraddlingMeshTable& Build() { return Build(Links); }

    RenderQueue Drawn(std::initializer_list<StoragePartitionId> partitions, const CameraRenderData& eye,
                      SkinnedPoseFrameData* poses = nullptr)
    {
        RenderQueue queue;
        RenderExtractionSystem extraction;
        extraction.Extract(Entities, Holding(partitions),
                           RenderExtractCaches{ Meshes, Materials, MaterialSets, nullptr, &SkinnedMeshes }, eye, queue,
                           1.0, poses, nullptr, &Table);
        return queue;
    }

    ShadowCasterSet CastBy(std::initializer_list<StoragePartitionId> partitions)
    {
        ShadowCasterSet casters;
        ShadowCasterExtractionSystem extraction;
        extraction.Extract(Entities, Holding(partitions), Meshes, Materials, MaterialSets, casters, true, 1.0,
                           &Table);
        return casters;
    }
};

// Drawn half way over on its side and a little below where it stands, as after a tilted link.
void LeanBody(World& world, EntityId body)
{
    WorldTransformHistory& history = *world.TryGet<WorldTransformHistory>(body);
    history.Stance = DrawnStance::Righting;
    history.Lean = { .Offset = Vec3d(0.02f, -0.05f, -0.03f), .Turn = Quatf::FromPitchYawRoll(0.2f, 0.1f, 0.7f) };
}

bool IsDrawnAt(const Mat4& matrix, const Transform3f& pose)
{
    const Mat4 expected = pose.ToMat4();
    for (int row = 0; row < 3; ++row)
        for (int column = 0; column < 4; ++column)
            if (std::abs(matrix[row][column] - expected[row][column]) > 1.0e-5f)
                return false;
    return true;
}

float XOf(const RenderQueueItem& item)
{
    return item.WorldMatrix[0][3];
}

bool KeepsFrontOf(const Plane& plane, const ApertureFrame& frame)
{
    return plane.NearlyEquals(Plane::FromNormalAndPoint(frame.Normal, frame.Origin), 1.0e-4f);
}
} // namespace

TEST(StraddlingMeshes, AMeshReachingThroughTheOpeningItStandsInFrontOfStraddlesIt)
{
    StraddleScene scene;
    const EntityId cube = scene.CubeThroughTheRoomEnd();
    const StraddlingMeshTable& table = scene.Build();
    ASSERT_EQ(table.Entries().size(), 1u);
    const StraddlingMesh& entry = table.Entries()[0];
    EXPECT_EQ(entry.Entity, cube);
    EXPECT_EQ(entry.Near, DockSide::A);
    EXPECT_EQ(entry.NearPartition, kRoom);
    EXPECT_EQ(entry.FarPartition, kHall);
    EXPECT_TRUE(KeepsFrontOf(entry.NearPlane, scene.Links[0].FrameA));
    EXPECT_TRUE(KeepsFrontOf(entry.FarPlane, scene.Links[0].FrameB));
    EXPECT_NEAR(entry.CarriedPose.Position.X, kHallEnd.X, 1.0e-4f);
    EXPECT_EQ(entry.Carried, EntityImage::CarriedOutOf(scene.Links[0].Id, DockSide::B));
}

TEST(StraddlingMeshes, ABodyTurningUprightIsDrawnInOnePoseByEveryReader)
{
    for (const float inFront : { 4.0f, 0.2f })
    {
        SCOPED_TRACE(inFront);
        StraddleScene scene;
        const EntityId root = scene.Root(Vec3d{ 0.0f, 0.0f, -inFront });
        scene.WithCube(root);
        const EntityId box = scene.Child(root, Vec3d{ 0.0f, 0.4f, 0.0f });
        scene.WithCube(box);
        const EntityId skinned = scene.Child(root, Vec3d{ 0.3f, 0.0f, 0.0f });
        scene.WithBody(skinned);
        LeanBody(scene.Entities, root);
        scene.Entities.AdvanceFrame();
        PropagateTransforms(scene.Entities, StraddleScene::Holding({ kRoom }), TransformPropagationDomain::Presentation,
                            false, 1.0);

        const bool straddles = inFront < 1.0f;
        const StraddlingMeshTable& table = scene.Build();
        EXPECT_EQ(table.Entries().size(), straddles ? 3u : 0u);
        SkinnedPoseFrameData poses;
        const RenderQueue near = scene.Drawn({ kRoom }, scene.RoomEye, &poses);
        const RenderQueue far = scene.Drawn({ kHall }, scene.HallEye);
        const ShadowCasterSet cast = scene.CastBy({ kRoom });
        const auto isDrawn = [](const auto& items, const Transform3f& pose) {
            return std::ranges::count_if(items, [&](const auto& item) { return IsDrawnAt(item.WorldMatrix, pose); });
        };
        ASSERT_EQ(near.Opaque().size(), 3u);
        EXPECT_EQ(poses.Instances.size(), 1u);
        for (const EntityId entity : { root, box, skinned })
        {
            const Transform3f pose = PresentationPoseOf(scene.Entities, entity, 1.0);
            EXPECT_NE(pose, PlacedPoseOf(scene.Entities, entity, 1.0));
            EXPECT_EQ(isDrawn(near.Opaque(), pose), 1);
            EXPECT_EQ(isDrawn(far.Opaque(), scene.Links[0].AToB * pose), straddles ? 1 : 0);
            if (entity != skinned)
            {
                EXPECT_EQ(isDrawn(cast.Items, pose), 1);
            }
        }
    }
}

TEST(StraddlingMeshes, AMeshReachingPastThePlaneBesideTheOpeningDoesNotStraddleIt)
{
    StraddleScene scene;
    scene.WithCube(scene.Root(Vec3d{ 2.0f, 0.0f, -0.2f }));
    EXPECT_TRUE(scene.Build().Empty());
}

TEST(StraddlingMeshes, AMeshBehindAFreestandingOpeningReachingOutOfItsFrontDoesNotStraddleIt)
{
    StraddleScene scene;
    scene.WithCube(scene.Root(Vec3d{ 0.0f, 0.0f, 0.2f }));
    EXPECT_TRUE(scene.Build().Empty());
}

// A car comes out with its origin still behind the exit, or goes in on its back with the origin ahead.
TEST(StraddlingMeshes, ARootStandsOnTheSideOfThePointItCrossesBy)
{
    StraddleScene scene;
    const EntityId out = scene.Root(Vec3d{ 0.0f, 0.0f, 0.1f });
    scene.WithCube(out);
    ASSERT_TRUE(scene.Build().Empty()) << "its origin is behind the plane";

    // Turned round, so the point is found in the root's own space.
    WorldTransformHistory& history = *scene.Entities.TryGet<WorldTransformHistory>(out);
    history.Previous.Rotation = history.Current.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f));
    CrossingPoints& points = scene.Entities.AddResource<CrossingPoints>();
    points.Replace(std::array{ CrossingPoint{ .Root = out, .Local = Vec3d{ 0.0f, 0.0f, 0.3f } } });
    ASSERT_EQ(scene.Build().Entries().size(), 1u);
    EXPECT_EQ(scene.Table.Entries()[0].Entity, out);

    points.Replace(std::array{ CrossingPoint{ .Root = out, .Local = Vec3d{ 0.0f, 0.0f, -0.3f } } });
    EXPECT_TRUE(scene.Build().Empty());
}

TEST(StraddlingMeshes, AMeshWhollyInFrontDoesNotStraddle)
{
    StraddleScene scene;
    scene.WithCube(scene.Root(Vec3d{ 0.0f, 0.0f, -0.6f }));
    EXPECT_TRUE(scene.Build().Empty());
}

TEST(StraddlingMeshes, ARootFartherThanTheMoverReachIsNotConsideredEvenIfItsMeshReachesThrough)
{
    StraddleScene scene;
    const EntityId far = scene.Root(Vec3d{ 0.0f, 0.0f, -(kStraddlingRootReach + 0.1f) });
    const EntityId limb = scene.Child(far, Vec3d{ 0.0f, 0.0f, kStraddlingRootReach + 0.1f });
    scene.WithCube(limb);
    EXPECT_TRUE(scene.Build().Empty());

    StraddleScene within;
    const EntityId near = within.Root(Vec3d{ 0.0f, 0.0f, -(kStraddlingRootReach - 0.1f) });
    within.WithCube(within.Child(near, Vec3d{ 0.0f, 0.0f, kStraddlingRootReach - 0.1f }));
    EXPECT_EQ(within.Build().Entries().size(), 1u);
}

TEST(StraddlingMeshes, AOneWayExitStraddlesOnlyForARootThatCameOutOfIt)
{
    // Travellers enter at A only, so end B shows no way through.
    StraddleScene scene(DockDirectionAToB);
    const EntityId cube = scene.Root(kHallEnd + Vec3d{ 0.0f, 0.0f, 0.2f }, kHall);
    scene.WithCube(cube);
    EXPECT_TRUE(scene.Build().Empty());

    scene.Entities.AddResource<RecentLinkExits>().Record(cube, scene.Links[0].Id, DockSide::B);
    const StraddlingMeshTable& table = scene.Build();
    ASSERT_EQ(table.Entries().size(), 1u);
    EXPECT_EQ(table.Entries()[0].Near, DockSide::B);
    EXPECT_EQ(table.Entries()[0].FarPartition, kRoom);
}

TEST(StraddlingMeshes, ChildrenAndAttachmentsStraddleWithTheirRoot)
{
    StraddleScene scene;
    const EntityId root = scene.Root(Vec3d{ 0.0f, 0.0f, -1.0f });
    const EntityId held = scene.Child(root, Vec3d{ 0.0f, 0.0f, 0.8f });
    scene.WithCube(held);
    const EntityId clear = scene.Child(root, Vec3d{ 0.0f, 0.0f, -0.5f });
    scene.WithCube(clear);

    const StraddlingMeshTable& table = scene.Build();
    ASSERT_EQ(table.Entries().size(), 1u);
    EXPECT_EQ(table.Entries()[0].Entity, held);
}

TEST(StraddlingMeshes, ANestedChildAndAChildStoredInAnotherZoneStraddleWithTheirRoot)
{
    StraddleScene scene;
    const EntityId root = scene.Root(Vec3d{ 0.0f, 0.0f, -1.0f });
    const EntityId arm = scene.Child(root, Vec3d{ 0.0f, 0.0f, 0.4f });
    const EntityId hand = scene.Child(arm, Vec3d{ 0.0f, 0.0f, 0.4f });
    scene.WithCube(hand);
    const EntityId carried = scene.Entities.CreateEntity(kHall);
    LocalTransform pose{};
    pose.Value.Position = Vec3d{ 0.0f, 0.0f, 0.9f };
    scene.Entities.AddComponent(carried, pose);
    scene.Entities.AddComponent(carried, WorldTransform{});
    scene.Entities.AddComponent(carried, Parent{ root });
    scene.Entities.AddComponent(carried, PresentedWith{ root });
    scene.WithCube(carried);
    PropagateTransforms(scene.Entities);

    const StraddlingMeshTable& table = scene.Build();
    ASSERT_EQ(table.Entries().size(), 2u);
    std::vector<EntityId> straddlers;
    for (const StraddlingMesh& entry : table.Entries())
        straddlers.push_back(entry.Entity);
    EXPECT_TRUE(std::ranges::find(straddlers, hand) != straddlers.end());
    EXPECT_TRUE(std::ranges::find(straddlers, carried) != straddlers.end());
}

TEST(StraddlingMeshes, AChildMovedToAnotherRootBetweenBuildsStraddlesWithTheNewOne)
{
    StraddleScene scene;
    const EntityId near = scene.Root(Vec3d{ 0.0f, 0.0f, -1.0f });
    const EntityId far = scene.Root(Vec3d{ 8.0f, 0.0f, -6.0f });
    const EntityId limb = scene.Child(far, Vec3d{ -8.0f, 0.0f, 5.8f });
    scene.WithCube(limb);
    EXPECT_TRUE(scene.Build().Empty()) << "its root is far from every opening";

    scene.Entities.AdvanceFrame();
    scene.Entities.TryGet<Parent>(limb)->Entity = near;
    scene.Entities.TryGet<LocalTransform>(limb)->Value.Position = Vec3d{ 0.0f, 0.0f, 0.8f };
    PropagateTransforms(scene.Entities);
    ASSERT_EQ(scene.Build().Entries().size(), 1u);
    EXPECT_EQ(scene.Table.Entries()[0].Entity, limb);

    scene.Entities.AdvanceFrame();
    scene.Entities.DestroyEntity(limb);
    PropagateTransforms(scene.Entities);
    EXPECT_TRUE(scene.Build().Empty());
}

TEST(StraddlingMeshes, ARootStoredInAZoneNobodyWalksButStandingInAWalkedOneStraddles)
{
    StraddleScene scene;
    constexpr StoragePartitionId kElsewhere{ 9 };
    const EntityId root = scene.Root(Vec3d{ 0.0f, 0.0f, -0.2f }, kElsewhere);
    scene.WithCube(root);
    EXPECT_TRUE(scene.Build().Empty()) << "nothing says it stands in the room";

    const std::array<EntityId, 1> group{ root };
    ASSERT_TRUE(scene.Entities.AddResource<DisplacedEntities>().Record(scene.Entities, group, ZoneId{ 1 }, kRoom));
    const StraddlingMeshTable& table = scene.Build();
    ASSERT_EQ(table.Entries().size(), 1u);
    EXPECT_EQ(table.Entries()[0].Entity, root);
    EXPECT_EQ(table.Entries()[0].StoredIn, kElsewhere);
    EXPECT_EQ(table.Entries()[0].Near, DockSide::A);
}

TEST(StraddlingMeshes, ARootStoredInAWalkedZoneButStandingInAnotherIsNotTestedAtItsStoredPosition)
{
    StraddleScene scene;
    const EntityId root = scene.Root(Vec3d{ 0.0f, 0.0f, -0.2f });
    scene.WithCube(root);
    const std::array<EntityId, 1> group{ root };
    ASSERT_TRUE(scene.Entities.AddResource<DisplacedEntities>().Record(scene.Entities, group, ZoneId{ 1 },
                                                                       StoragePartitionId{ 9 }));
    EXPECT_TRUE(scene.Build().Empty());
}

TEST(StraddlingMeshes, ARootStoredInAWalkedZoneAndRecordedDisplacedIsTestedOnce)
{
    StraddleScene scene;
    const EntityId root = scene.Root(Vec3d{ 0.0f, 0.0f, -0.2f }, kHall);
    scene.WithCube(root);
    const std::array<EntityId, 1> group{ root };
    ASSERT_TRUE(scene.Entities.AddResource<DisplacedEntities>().Record(scene.Entities, group, ZoneId{ 1 }, kRoom));
    EXPECT_EQ(scene.Build().Entries().size(), 1u);
}

TEST(StraddlingMeshes, AFrameWithAnActiveLinkReadiesTheClippedPipelinesBeforeAnyHalfIsDrawn)
{
    StraddleScene scene;
    scene.WithCube(scene.Root(Vec3d{ 0.0f, 0.0f, -6.0f }));
    (void)scene.Build();
    EXPECT_TRUE(scene.Table.LinksActive());
    EXPECT_TRUE(scene.Drawn({ kRoom }, scene.RoomEye).LinksActive());
    EXPECT_FALSE(scene.Drawn({ kRoom }, scene.RoomEye).HasItemsDrawnInPart());
    EXPECT_TRUE(scene.CastBy({ kRoom }).LinksActive);

    (void)scene.Build({});
    EXPECT_FALSE(scene.Table.LinksActive());
    EXPECT_FALSE(scene.Drawn({ kRoom }, scene.RoomEye).LinksActive());
    EXPECT_FALSE(scene.CastBy({ kRoom }).LinksActive);
}

TEST(StraddlingMeshes, AViewHoldingTheNearSideDrawsOnlyTheNearHalfNeverTheWholeMesh)
{
    StraddleScene scene;
    scene.CubeThroughTheRoomEnd();
    (void)scene.Build();
    const RenderQueue queue = scene.Drawn({ kRoom, PersistentStoragePartition }, scene.RoomEye);
    ASSERT_EQ(queue.Opaque().size(), 1u);
    ASSERT_TRUE(queue.Opaque()[0].ClipPlane.has_value());
    EXPECT_TRUE(KeepsFrontOf(*queue.Opaque()[0].ClipPlane, scene.Links[0].FrameA));
    EXPECT_NEAR(XOf(queue.Opaque()[0]), 0.0f, 1.0e-4f);
}

TEST(StraddlingMeshes, ALinkedViewOfTheFarSideDrawsTheCarriedHalf)
{
    StraddleScene scene;
    scene.CubeThroughTheRoomEnd();
    (void)scene.Build();
    const RenderQueue queue = scene.Drawn({ kHall, PersistentStoragePartition }, scene.HallEye);
    ASSERT_EQ(queue.Opaque().size(), 1u);
    ASSERT_TRUE(queue.Opaque()[0].ClipPlane.has_value());
    EXPECT_TRUE(KeepsFrontOf(*queue.Opaque()[0].ClipPlane, scene.Links[0].FrameB));
    EXPECT_NEAR(XOf(queue.Opaque()[0]), kHallEnd.X, 1.0e-4f);
    EXPECT_EQ(queue.Opaque()[0].LightmapTextureIndex, UINT32_MAX);
}

TEST(StraddlingMeshes, AViewHoldingBothSidesDrawsBothHalves)
{
    StraddleScene scene;
    scene.CubeThroughTheRoomEnd();
    (void)scene.Build();
    const RenderQueue queue = scene.Drawn({ kRoom, kHall }, scene.HallEye);
    ASSERT_EQ(queue.Opaque().size(), 1u) << "the hall eye sees only the carried half";
    const RenderQueue fromAbove =
        scene.Drawn({ kRoom, kHall }, LinkedViewTestScene::Eye(Vec3d{ 10.0f, 40.0f, 0.0f }, 0.0f, -90.0f));
    ASSERT_EQ(fromAbove.Opaque().size(), 2u);
    EXPECT_TRUE(fromAbove.Opaque()[0].ClipPlane.has_value());
    EXPECT_TRUE(fromAbove.Opaque()[1].ClipPlane.has_value());
}

TEST(StraddlingMeshes, ACameraExcludingTheRootHidesOnlyTheImageItsEyeStandsIn)
{
    constexpr std::uint64_t kTopBit = std::uint64_t{ 1 } << 63;
    struct Row
    {
        const char* Eye;
        EntityImage Image;
        bool Whole;
        bool NearHalf;
        bool FarHalf;
    };
    const Row rows[] = {
        { "where the body stands", EntityImage::WhereItStands(), false, false, true },
        { "carried out of the hall end", EntityImage::CarriedOutOf(LinkId{ 7 }, DockSide::B), true, true, false },
        { "carried out of the room end", EntityImage::CarriedOutOf(LinkId{ 7 }, DockSide::A), true, true, true },
        { "carried out of another link", EntityImage::CarriedOutOf(LinkId{ 8 }, DockSide::B), true, true, true },
        { "carried out of a link differing in its top bit", EntityImage::CarriedOutOf(LinkId{ 7 | kTopBit }, DockSide::B),
          true, true, true },
        { "past two links", EntityImage::None(), true, true, true },
    };
    for (const bool skinned : { false, true })
    {
        StraddleScene straddling;
        const EntityId through = straddling.Root(Vec3d{ 0.0f, 0.0f, -0.2f });
        StraddleScene clear;
        const EntityId inFront = clear.Root(Vec3d{ 0.0f, 0.0f, -0.6f });
        skinned ? straddling.WithBody(through) : straddling.WithCube(through);
        skinned ? clear.WithBody(inFront) : clear.WithCube(inFront);
        ASSERT_EQ(straddling.Build().Entries().size(), 1u);
        ASSERT_TRUE(clear.Build().Empty());

        CameraRenderData above = LinkedViewTestScene::Eye(Vec3d{ 10.0f, 40.0f, 0.0f }, 0.0f, -90.0f);
        for (const Row& row : rows)
        {
            SCOPED_TRACE(std::string(skinned ? "skinned, " : "static, ") + row.Eye);
            above.ExcludedImage = row.Image;
            above.ExcludedEntity = inFront;
            EXPECT_EQ(clear.Drawn({ kRoom, kHall }, above).Opaque().size(), row.Whole ? 1u : 0u);

            above.ExcludedEntity = through;
            bool nearHalf = false;
            bool farHalf = false;
            const RenderQueue halves = straddling.Drawn({ kRoom, kHall }, above);
            for (const RenderQueueItem& item : halves.Opaque())
            {
                ASSERT_TRUE(item.ClipPlane.has_value());
                nearHalf |= KeepsFrontOf(*item.ClipPlane, straddling.Links[0].FrameA);
                farHalf |= KeepsFrontOf(*item.ClipPlane, straddling.Links[0].FrameB);
            }
            EXPECT_EQ(nearHalf, row.NearHalf);
            EXPECT_EQ(farHalf, row.FarHalf);
        }
    }
}

TEST(StraddlingMeshes, ShadowCastersGetBothHalvesUnderDistinctKeys)
{
    StraddleScene scene;
    const EntityId cube = scene.CubeThroughTheRoomEnd();
    (void)scene.Build();
    const ShadowCasterSet casters = scene.CastBy({ kRoom, kHall });
    ASSERT_EQ(casters.Items.size(), 2u);
    EXPECT_TRUE(casters.ClippedItems);
    ASSERT_EQ(casters.Records.size(), 2u);
    EXPECT_EQ(casters.Records[0].Key.Entity, cube);
    EXPECT_EQ(casters.Records[1].Key.Entity, cube);
    EXPECT_NE(casters.Records[0].Key.Scope, casters.Records[1].Key.Scope);
}

// The far half's caster scope names no link, so an entity reaching through two
// openings at once must straddle one.
TEST(StraddlingMeshes, AMeshReachingThroughTwoOpeningsStraddlesOneAndCastsTwoHalves)
{
    StraddleScene scene;
    scene.Links.push_back(LinkedViewTestScene::Link(8, LinkedViewTestScene::Aperture(Vec3d::Zero(), 0.0f),
                                                    LinkedViewTestScene::Aperture(kHallEnd + Vec3d{ 0.0f, 0.0f, 20.0f },
                                                                                  180.0f),
                                                    kRoom, kHall));
    const EntityId cube = scene.CubeThroughTheRoomEnd();
    ASSERT_EQ(scene.Build().Entries().size(), 1u);
    const ShadowCasterSet casters = scene.CastBy({ kRoom, kHall });
    ASSERT_EQ(casters.Records.size(), 2u);
    EXPECT_EQ(casters.Records[0].Key.Entity, cube);
    EXPECT_EQ(casters.Records[1].Key.Entity, cube);
    EXPECT_NE(casters.Records[0].Key, casters.Records[1].Key);
}

TEST(StraddlingMeshes, ASkinnedMeshIsPosedOnceAndDrawnAsBothHalves)
{
    StraddleScene scene;
    const EntityId root = scene.Root(Vec3d{ 0.0f, 0.0f, -0.2f });
    scene.WithBody(root);
    (void)scene.Build();
    SkinnedPoseFrameData poses;
    const RenderQueue near = scene.Drawn({ kRoom }, scene.RoomEye, &poses);
    poses.IndexInstances();
    const RenderQueue far = scene.Drawn({ kHall }, scene.HallEye, &poses);
    ASSERT_EQ(near.Opaque().size(), 1u);
    ASSERT_EQ(far.Opaque().size(), 1u);
    ASSERT_EQ(poses.Instances.size(), 1u);
    EXPECT_EQ(poses.Instances[0].Key.Scope, 0u);
    EXPECT_EQ(near.Opaque()[0].PoseSlot, 0u);
    EXPECT_EQ(far.Opaque()[0].PoseSlot, 0u);

    SkinnedPoseFrameData once;
    const RenderQueue both =
        scene.Drawn({ kRoom, kHall }, LinkedViewTestScene::Eye(Vec3d{ 10.0f, 40.0f, 0.0f }, 0.0f, -90.0f), &once);
    ASSERT_EQ(both.Opaque().size(), 2u);
    EXPECT_EQ(once.Instances.size(), 1u);
}

// Its rest box a metre and a half short of the opening, its arm posed through it.
TEST(StraddlingMeshes, ASkinnedMeshStraddlesByWhereItsPosedLimbsReach)
{
    StraddleScene scene;
    SkinnedBody body;
    body.AddJoint(-1, Vec3d::Zero());
    body.AddJoint(0, Vec3d::Zero());
    for (const float side : { -0.1f, 0.1f })
        for (const std::uint16_t joint : { std::uint16_t{ 0 }, std::uint16_t{ 1 } })
            body.AddVertex(Vec3d(side, side, side), { .Joints = { joint }, .Weights = { 255 } });
    std::vector<Transform3f> pose = body.BindPose();

    GpuStaticMesh mesh = *scene.SkinnedMeshes.Get(scene.Body);
    mesh.LocalBounds = Aabb3d(Vec3d(-0.1f, -0.1f, -0.1f), Vec3d(0.1f, 0.1f, 0.1f));
    const SkeletonHandle skeleton = scene.Skeletons.Register("asset://test/arm.sskel", SkeletonData(body.Skeleton));
    MeshSkinning skinning;
    skinning.JointCount = 2;
    scene.Body = scene.SkinnedMeshes.Adopt("reaching", mesh, BufferHandle{}, skinning,
                                           scene.Skeletons.AcquireOwned("asset://test/arm.sskel"), body.JointBoxes());
    const EntityId root = scene.Root(Vec3d(0.0f, 0.0f, -1.6f));
    scene.WithBody(root);
    EXPECT_TRUE(scene.Build().Empty()) << "unposed, it stands clear";

    AnimPosePool& pool = scene.Entities.AddResource<AnimPosePool>();
    AnimPoseState state;
    state.Slot = pool.Allocate(root);
    scene.Entities.AddComponent(root, state);
    AnimPosePool::Slot& slot = *pool.Find(state.Slot, root);
    slot.Shape(2, 1);
    slot.Skeleton = skeleton;
    pose[1].Position = Vec3d(0.0f, 0.0f, 2.0f);
    slot.Simulated.Advance(pose, 0);
    EXPECT_EQ(scene.Build().Entries().size(), 1u) << "posed, its arm is through the opening";
}

TEST(StraddlingMeshes, AFrameWithoutLinksBuildsNothingAndDrawsNothingClipped)
{
    StraddleScene scene;
    scene.CubeThroughTheRoomEnd();
    EXPECT_TRUE(scene.Build({}).Empty());
    const RenderQueue queue = scene.Drawn({ kRoom }, scene.RoomEye);
    ASSERT_EQ(queue.Opaque().size(), 1u);
    EXPECT_FALSE(queue.HasItemsDrawnInPart());
    EXPECT_FALSE(queue.Opaque()[0].ClipPlane.has_value());
}

// The pre-pass's cost a frame against movers, links and parented entities in zones no
// link touches: docs/plans/evidence/spatial-portals/straddling-meshes/README.md.
TEST(StraddlingMeshBench, Generate)
{
    const char* out = std::getenv("SENCHA_STRADDLING_BENCH_OUT");
    if (out == nullptr)
        GTEST_SKIP() << "set SENCHA_STRADDLING_BENCH_OUT to record the straddling mesh bench";
    const std::filesystem::path csv(out);
    if (csv.has_parent_path())
        std::filesystem::create_directories(csv.parent_path());
    std::ofstream file(csv);
    file << "links,movers,unrelated,straddling,builds,ns_per_build,ns_per_mover\n";

    struct Case
    {
        int Links;
        int Movers;
        int Unrelated;
    };
    std::vector<Case> cases;
    for (const int linkCount : { 0, 1, 4, 16 })
        for (const int moverCount : { 1000, 4000, 16000 })
            cases.push_back(Case{ linkCount, moverCount, 0 });
    for (const int unrelated : { 0, 10000, 50000 })
        cases.push_back(Case{ 1, 1, unrelated });

    constexpr StoragePartitionId kElsewhere{ 9 };
    constexpr int kChildrenPerUnrelatedRoot = 10;
    constexpr int kBuilds = 300;
    for (const Case& bench : cases)
    {
        const int linkCount = bench.Links;
        const int moverCount = bench.Movers;
        StraddleScene scene;
        scene.Links.clear();
        for (int link = 0; link < linkCount; ++link)
            scene.Links.push_back(LinkedViewTestScene::Link(
                100u + static_cast<std::uint64_t>(link),
                LinkedViewTestScene::Aperture(Vec3d{ static_cast<float>(link) * 6.0f, 0.0f, 0.0f }, 0.0f),
                LinkedViewTestScene::Aperture(kHallEnd + Vec3d{ static_cast<float>(link) * 6.0f, 0.0f, 0.0f }, 180.0f),
                kRoom, kHall));
        const auto attach = [&](EntityId root) {
            const EntityId attachment = scene.Entities.CreateEntity(scene.Entities.GetEntityPartition(root));
            LocalTransform local{};
            local.Value.Position = Vec3d{ 0.0f, 0.5f, 0.0f };
            scene.Entities.AddComponent(attachment, local);
            scene.Entities.AddComponent(attachment, WorldTransform{});
            scene.Entities.AddComponent(attachment, Parent{ root });
            scene.Entities.AddComponent(attachment, PresentedWith{ root });
            return attachment;
        };
        // One mover in a hundred straddles an opening; the rest stand in the room
        // away from every one. Every other mover carries an attachment.
        for (int index = 0; index < moverCount; ++index)
        {
            const bool straddles = linkCount > 0 && index % 100 == 0;
            const Vec3d at = straddles
                ? Vec3d{ static_cast<float>((index / 100) % linkCount) * 6.0f, 0.0f, -0.2f }
                : Vec3d{ static_cast<float>(index % 100) * 1.0f, 0.0f, -10.0f - static_cast<float>(index / 100) };
            const EntityId root = scene.Root(at);
            scene.WithCube(root);
            if (index % 2 == 0)
                scene.WithCube(attach(root));
        }
        // Parented entities in a zone no link touches: no build may visit them.
        EntityId unrelatedRoot{};
        for (int index = 0; index < bench.Unrelated; ++index)
        {
            if (index % kChildrenPerUnrelatedRoot == 0)
                unrelatedRoot = scene.Root(Vec3d{ 50.0f, 0.0f, 50.0f }, kElsewhere);
            (void)attach(unrelatedRoot);
        }
        PropagateTransforms(scene.Entities);

        std::size_t straddling = scene.Build().Entries().size();
        const auto start = std::chrono::steady_clock::now();
        for (int build = 0; build < kBuilds; ++build)
            straddling = scene.Build().Entries().size();
        const auto elapsed = std::chrono::steady_clock::now() - start;
        const double ns =
            static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()) / kBuilds;
        file << linkCount << ',' << moverCount << ',' << bench.Unrelated << ',' << straddling << ',' << kBuilds << ','
             << ns << ',' << ns / moverCount << '\n';
        std::printf("links %d movers %d unrelated %d straddling %zu: %.0f ns a build\n", linkCount, moverCount,
                    bench.Unrelated, straddling, ns);
    }
}
