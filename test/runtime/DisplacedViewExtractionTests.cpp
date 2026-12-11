// A view draws what stands in its zones, once: an entity stored in one zone and
// standing in another is drawn by the views holding the zone it stands in, not by
// a view holding only the zone storing it, and only once by a view holding both.
// Mesh, skinned mesh, light and shadow-caster extraction all follow the one rule.

#include "LinkedViewTestScene.h"

#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/PointLightComponent.h>
#include <render/ShadowCasterSet.h>
#include <render/SkinnedPoseFrameData.h>
#include <render/StaticMeshComponent.h>
#include <render/extract/LightExtractionSystem.h>
#include <render/extract/RenderExtractionSystem.h>
#include <render/extract/ShadowCasterExtractionSystem.h>
#include <render/skinned_mesh/SkinnedMeshCache.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/RuntimeWorld.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>
#include <zone/DisplacedEntities.h>

#include <gtest/gtest.h>

#include <array>
#include <vector>

namespace
{
constexpr StoragePartitionId kRoom{ 3 };
constexpr StoragePartitionId kHall{ 4 };
constexpr ZoneId kHallZone{ 0x92 };

struct DisplacedScene
{
    LoggingProvider Logging;
    StaticMeshCache Meshes{ Logging, GpuBuffers{} };
    SkinnedMeshCache SkinnedMeshes{ Logging, GpuBuffers{} };
    MaterialCache Materials;
    MaterialSetCache MaterialSets{ &Materials };
    World Entities;
    StaticMeshHandle Cube;
    SkinnedMeshHandle Body;
    MaterialSetHandle Set;
    CameraRenderData Eye = LinkedViewTestScene::Eye(Vec3d{ 0.0f, 0.0f, 8.0f }, 0.0f);

    DisplacedScene()
    {
        Entities.RegisterComponent<WorldTransform>();
        Entities.RegisterComponent<RelocationSerial>();
        Entities.RegisterComponent<WorldTransformHistory>();
        Entities.RegisterComponent<StaticMeshComponent>();
        Entities.RegisterComponent<SkinnedMeshComponent>();
        Entities.RegisterComponent<PointLightComponent>();

        GpuStaticMesh mesh;
        mesh.LocalBounds = Aabb3d(Vec3d(-0.5f, -0.5f, -0.5f), Vec3d(0.5f, 0.5f, 0.5f));
        mesh.Sections.push_back({ .IndexOffset = 0, .IndexCount = 3, .MaterialSlot = 0 });
        Cube = Meshes.Adopt("cube", mesh);
        MeshSkinning skinning;
        skinning.JointCount = 2;
        Body = SkinnedMeshes.Adopt("body", mesh, BufferHandle{}, skinning, {});
        const std::array<MaterialHandle, 1> slots{ Materials.Create(Material{}) };
        Set = MaterialSets.Acquire(slots);
    }

    EntityId Placed(StoragePartitionId partition, float x)
    {
        const EntityId entity = Entities.CreateEntity(partition);
        WorldTransform transform{};
        transform.Value.Position = Vec3d(x, 0.0f, 0.0f);
        Entities.AddComponent(entity, transform);
        return entity;
    }

    EntityId StaticMesh(StoragePartitionId partition, float x)
    {
        const EntityId entity = Placed(partition, x);
        StaticMeshComponent mesh;
        mesh.Mesh = Cube;
        mesh.Materials = Set;
        Entities.AddComponent(entity, mesh);
        return entity;
    }

    EntityId SkinnedMesh(StoragePartitionId partition, float x)
    {
        const EntityId entity = Placed(partition, x);
        SkinnedMeshComponent mesh;
        mesh.Mesh = Body;
        mesh.Materials = Set;
        Entities.AddComponent(entity, mesh);
        return entity;
    }

    void StandInTheHall(EntityId stored)
    {
        if (!Entities.HasResource<DisplacedEntities>())
            Entities.AddResource<DisplacedEntities>();
        EXPECT_TRUE(Entities.GetResource<DisplacedEntities>().Record(Entities, std::span(&stored, 1), kHallZone, kHall));
    }

    static StoragePartitionSet Holding(std::initializer_list<StoragePartitionId> partitions)
    {
        StoragePartitionSet set;
        for (const StoragePartitionId partition : partitions)
            set.Add(partition);
        return set;
    }

    RenderQueue Drawn(std::initializer_list<StoragePartitionId> partitions, SkinnedPoseFrameData* poses = nullptr,
                      double alpha = 1.0)
    {
        RenderQueue queue;
        RenderExtractionSystem extraction;
        extraction.Extract(Entities, Holding(partitions),
                           RenderExtractCaches{ Meshes, Materials, MaterialSets, nullptr, &SkinnedMeshes }, Eye, queue,
                           alpha, poses);
        return queue;
    }

    std::vector<float> LitBy(std::initializer_list<StoragePartitionId> partitions)
    {
        RenderLightSet lights;
        std::vector<SpotShadowRequest> spot;
        std::vector<PointShadowRequest> point;
        LightExtractionSystem extraction;
        extraction.Extract(Entities, Holding(partitions), Eye, lights, spot, point);
        std::vector<float> lit;
        for (std::uint32_t light = 0; light < lights.Count; ++light)
            lit.push_back(lights.Lights[light].PositionRange.X);
        return lit;
    }

    ShadowCasterSet CastBy(std::initializer_list<StoragePartitionId> partitions, double alpha = 1.0)
    {
        ShadowCasterSet casters;
        ShadowCasterExtractionSystem extraction;
        extraction.Extract(Entities, Holding(partitions), Meshes, Materials, MaterialSets, casters, true, alpha);
        return casters;
    }
};

float XOf(const RenderQueueItem& item)
{
    return item.WorldMatrix[0][3];
}
} // namespace

TEST(DisplacedViewExtraction, AViewHoldingTheZoneItStandsInDrawsItOnce)
{
    DisplacedScene scene;
    scene.StandInTheHall(scene.StaticMesh(kRoom, 0.0f));
    const RenderQueue queue = scene.Drawn({ kHall, PersistentStoragePartition });
    ASSERT_EQ(queue.Opaque().size(), 1u);
    EXPECT_EQ(queue.Opaque()[0].Mesh, scene.Cube);
}

TEST(DisplacedViewExtraction, AViewHoldingBothZonesDrawsItOnceNotTwice)
{
    DisplacedScene scene;
    scene.StandInTheHall(scene.StaticMesh(kRoom, 0.0f));
    EXPECT_EQ(scene.Drawn({ kRoom, kHall }).Opaque().size(), 1u);
}

TEST(DisplacedViewExtraction, AViewHoldingOnlyTheZoneStoringItSkipsItAndDrawsWhatStandsThere)
{
    DisplacedScene scene;
    scene.StandInTheHall(scene.StaticMesh(kRoom, 0.0f));
    (void)scene.StaticMesh(kRoom, 2.0f);
    const RenderQueue queue = scene.Drawn({ kRoom });
    ASSERT_EQ(queue.Opaque().size(), 1u);
    EXPECT_FLOAT_EQ(XOf(queue.Opaque()[0]), 2.0f);
}

TEST(DisplacedViewExtraction, ADisplacedEntityIsPosedBetweenTicksLikeAStoredOne)
{
    DisplacedScene scene;
    const EntityId bolt = scene.StaticMesh(kRoom, 0.0f);
    const EntityId resident = scene.StaticMesh(kHall, 0.0f);
    for (const EntityId entity : { bolt, resident })
    {
        WorldTransformHistory history;
        history.Previous.Position = Vec3d(0.0f, 0.0f, 0.0f);
        history.Current.Position = Vec3d(2.0f, 0.0f, 0.0f);
        history.State = HistoryState::Steady;
        scene.Entities.AddComponent(entity, history);
    }
    scene.StandInTheHall(bolt);
    const RenderQueue queue = scene.Drawn({ kHall }, nullptr, 0.5);
    ASSERT_EQ(queue.Opaque().size(), 2u);
    EXPECT_FLOAT_EQ(XOf(queue.Opaque()[0]), 1.0f);
    EXPECT_FLOAT_EQ(XOf(queue.Opaque()[1]), 1.0f);
}

TEST(DisplacedViewExtraction, ASkinnedDisplacedEntityTakesOnePoseSlotInTheViewsThatDrawIt)
{
    DisplacedScene scene;
    scene.StandInTheHall(scene.SkinnedMesh(kRoom, 0.0f));

    SkinnedPoseFrameData poses;
    const RenderQueue standing = scene.Drawn({ kHall }, &poses);
    ASSERT_EQ(standing.Opaque().size(), 1u);
    EXPECT_EQ(standing.Opaque()[0].SkinnedMesh, scene.Body);
    EXPECT_EQ(standing.Opaque()[0].PoseSlot, 0u);
    EXPECT_EQ(poses.Instances.size(), 1u);

    SkinnedPoseFrameData both;
    EXPECT_EQ(scene.Drawn({ kRoom, kHall }, &both).Opaque().size(), 1u);
    EXPECT_EQ(both.Instances.size(), 1u);

    SkinnedPoseFrameData stored;
    EXPECT_TRUE(scene.Drawn({ kRoom }, &stored).Opaque().empty());
    EXPECT_TRUE(stored.Instances.empty()) << "a skipped entity is not posed";
}

TEST(DisplacedViewExtraction, ALightFollowsTheSameRule)
{
    DisplacedScene scene;
    const EntityId bolt = scene.Placed(kRoom, 3.0f);
    scene.Entities.AddComponent(bolt, PointLightComponent{ .Intensity = 1.0f, .Range = 4.0f });
    scene.StandInTheHall(bolt);
    EXPECT_EQ(scene.LitBy({ kHall }).size(), 1u);
    EXPECT_EQ(scene.LitBy({ kRoom, kHall }).size(), 1u);
    EXPECT_TRUE(scene.LitBy({ kRoom }).empty());
}

TEST(DisplacedViewExtraction, ACasterFollowsTheSameRuleAndTheSamePoseAsItsMesh)
{
    DisplacedScene scene;
    const EntityId bolt = scene.StaticMesh(kRoom, 0.0f);
    WorldTransformHistory history;
    history.Current.Position = Vec3d(2.0f, 0.0f, 0.0f);
    history.State = HistoryState::Steady;
    scene.Entities.AddComponent(bolt, history);
    scene.StandInTheHall(bolt);

    const ShadowCasterSet standing = scene.CastBy({ kHall }, 0.5);
    ASSERT_EQ(standing.Items.size(), 1u);
    EXPECT_FLOAT_EQ(standing.Items[0].WorldMatrix[0][3], 1.0f);
    ASSERT_EQ(standing.Records.size(), 1u);
    EXPECT_EQ(standing.Records[0].Key.Entity, bolt);

    EXPECT_EQ(scene.CastBy({ kRoom, kHall }).Items.size(), 1u);
    EXPECT_TRUE(scene.CastBy({ kRoom }).Items.empty());
}
