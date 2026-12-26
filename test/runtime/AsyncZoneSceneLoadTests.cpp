// The scene-driven zone load: BeginLoadScene resolves the cooked scene
// through the asset front door, stages and parses on the task thread, commits
// residency at the drain, and imports through the ordinary hidden-partition
// path.

#include <core/assets/LooseFile.h>
#include <app/StagedSidecars.h>
#include <assets/material/MaterialAssetLoader.h>
#include <assets/runtime/AssetPreloader.h>
#include <assets/runtime/AssetSystem.h>
#include <assets/runtime/RegisterAssetKind.h>
#include <assets/scene/SceneAssetLoader.h>
#include <assets/scene/SceneCache.h>
#include <core/assets/AssetLease.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/FourCC.h>
#include <ecs/WorldComponentSchema.h>
#include <jobs/AsyncTaskQueue.h>
#include <render/MaterialCache.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/RuntimeWorld.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/ComponentSerializer.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializationContext.h>
#include <zone/AsyncZoneLoader.h>

#include "../support/SidecarFiles.h"
#include "SmapSceneFixture.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <semaphore>
#include <string>
#include <thread>
#include <vector>

struct ZoneSceneMarker
{
    int Value = 0;
};

template <>
struct TypeSchema<ZoneSceneMarker>
{
    static constexpr std::string_view Name = "zone_scene_marker";
    static constexpr std::uint32_t SceneChunkId = MakeFourCC('Z', 'S', 'M', 'K');

    static auto Fields()
    {
        return std::tuple{
            MakeField("value", &ZoneSceneMarker::Value),
        };
    }
};

namespace
{
    struct SceneZoneHarness
    {
        explicit SceneZoneHarness(std::size_t workers = 0)
            : Workers(workers)
            , Tasks(workers)
            , Schema([] {
                WorldComponentSchema schema;
                schema.Add<ZoneSceneMarker>();
                schema.Seal();
                return schema;
            }())
            , Registry(Logging)
            , Scenes(Logging)
            , SceneLoader(Logging, &Scenes, &Serializers)
            , Assets(Logging, Registry)
            , World(Schema)
            , SceneContext(Logging)
            , Loader(Tasks, World, Schema, Serializers, SceneContext, Runtime)
        {
            EXPECT_EQ(Serializers.Register(
                          std::make_unique<ComponentSerializer<ZoneSceneMarker>>()),
                      ComponentSerializerRegistry::RegisterResult::Added);
            RegisterAssetKind(Assets, AssetType::Scene, SceneLoader, &Scenes);
            RegisterAssetKind(Assets, AssetType::Material, MaterialLoader, &Materials);
        }

        // Rounds of work and commits until `done`; the work runs on this thread when the queue has none.
        template <typename Done>
        void DriveUntil(Done done)
        {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (!done())
            {
                ASSERT_LT(std::chrono::steady_clock::now(), deadline) << "timed out";
                if (Workers == 0)
                    (void)Tasks.PumpWork();
                if (Tasks.DrainCompletions() == 0)
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }

        const std::size_t Workers;
        LoggingProvider Logging;
        AsyncTaskQueue Tasks;
        ComponentSerializerRegistry Serializers;
        WorldComponentSchema Schema;
        AssetRegistry Registry;
        SceneCache Scenes;
        SceneAssetLoader SceneLoader;
        MaterialCache Materials;
        MaterialAssetLoader MaterialLoader{ Logging, &Materials, nullptr };
        AssetSystem Assets;
        AssetPreloader Preloader{ Logging, Registry, Assets, Tasks };
        // After the stores, as in the engine: a resident zone holds assets.
        RuntimeWorld World;
        SceneSerializationContext SceneContext;
        RuntimeFrameLoop Runtime;
        AsyncZoneLoader Loader;
    };

    // A two-entity scene with every sidecar.
    [[nodiscard]] SmapContents MakeZoneContents()
    {
        SmapContents contents;
        for (int i = 0; i < 2; ++i)
        {
            SmapEntityRecord record;
            record.Components.emplace_back(
                MakeComponentTypeId("zone_scene_marker"),
                JsonValue(JsonValue::Object{
                    { "value", JsonValue(static_cast<double>(i)) } }));
            contents.Entities.push_back(std::move(record));
        }
        contents.Sidecars = HallSidecars();
        return contents;
    }

    std::size_t CountMarkers(RuntimeWorld& world, ZoneId zone)
    {
        const RuntimeZoneRecord* record = world.FindZone(zone);
        if (record == nullptr)
            return 0;
        std::size_t count = 0;
        for (EntityId entity : world.Entities().GetAliveEntities())
        {
            if (world.Entities().GetEntityPartition(entity) == record->Partition
                && world.Entities().TryGet<ZoneSceneMarker>(entity) != nullptr)
                ++count;
        }
        return count;
    }

    // A scene that depends on one material, with everything it names: nothing here is a file.
    struct HallInMemory
    {
        explicit HallInMemory(SceneZoneHarness& h)
        {
            SmapContents contents = MakeZoneContents();
            contents.Dependencies.push_back({ Material.Id, Material.Path });
            std::vector<std::byte> bytes;
            EXPECT_TRUE(WriteSmap(contents, h.Serializers, bytes, nullptr));
            const std::string_view material = R"({"version": 2})";
            const auto materialBytes = std::as_bytes(std::span(material));
            EXPECT_TRUE(h.Registry.Register(InMemory(Scene, std::move(bytes))));
            EXPECT_TRUE(h.Registry.Register(InMemory(Material, { materialBytes.begin(), materialBytes.end() })));
            EXPECT_TRUE(h.Registry.Register(InMemory(contents.Sidecars.Collision->Shape, CollisionFileOf(std::byte{ 1 }))));
            EXPECT_TRUE(h.Registry.Register(InMemory(*contents.Sidecars.Probes, ProbeFileOf({ ProbeVolumeOf(5) }))));
            EXPECT_TRUE(h.Registry.Register(InMemory(*contents.Sidecars.Navigation, NavigationFileOf("humanoid"))));
            EXPECT_TRUE(h.Registry.Register(
                InMemory(*contents.Sidecars.Acoustics, EncodeAcousticZoneFile(AcousticsOver("surface.stone")))));
        }

        const AssetRef Scene = RefByPath(AssetType::Scene, "asset://levels/hall.smap");
        const AssetRef Material = RefByPath(AssetType::Material, "asset://materials/wall.smat");
    };

    class AsyncZoneSceneLoadOnWorkers : public ::testing::TestWithParam<std::size_t>
    {
    };
} // namespace

INSTANTIATE_TEST_SUITE_P(Workers, AsyncZoneSceneLoadOnWorkers, ::testing::Values(0u, 1u, 4u));

TEST_P(AsyncZoneSceneLoadOnWorkers, TheSceneWhatItDependsOnAndItsSidecarsLoadFromMemory)
{
    SceneZoneHarness h(GetParam());
    const HallInMemory hall(h);

    const ZoneId zone{ 5 };
    auto staged = std::make_shared<StagedSidecars>();
    bool materialWasReady = false;
    ASSERT_TRUE(h.Loader
                    .BeginLoadScene(
                        zone, hall.Scene.Path, h.Assets, h.Scenes, h.Preloader,
                        [staged, catalog = h.Assets.CatalogSnapshot()](const SmapContents& contents) {
                            *staged = StageSidecars(contents.Sidecars, *catalog);
                        },
                        [&](RuntimeWorld&, RuntimeZoneRecord&, const SmapContents&) {
                            materialWasReady = h.Materials.Find(hall.Material.Path).IsValid();
                            return true;
                        },
                        ZoneParticipation{ .Logic = true })
                    .IsValid());
    ASSERT_NO_FATAL_FAILURE(h.DriveUntil([&] { return !h.Loader.IsLoading(zone); }));

    EXPECT_TRUE(h.World.IsZoneResident(zone));
    EXPECT_EQ(CountMarkers(h.World, zone), 2u);
    EXPECT_TRUE(materialWasReady);
    EXPECT_EQ(staged->Faults, std::vector<std::string>{});
    EXPECT_EQ(staged->CollisionShape, std::vector<std::byte>{ std::byte{ 1 } });
    EXPECT_EQ(staged->Probes.value().Volumes.at(0).Priority, 5);
    EXPECT_EQ(staged->Navigation.value().Profiles.at(0).Name, "humanoid");
    EXPECT_EQ(staged->Acoustics.value().Zone.Nodes.size(), 1u);
}

TEST(AsyncZoneSceneLoad, AZoneWaitsForWhatItsSceneDependsOn)
{
    SceneZoneHarness h;
    const HallInMemory hall(h);
    const ZoneId zone{ 5 };
    bool finalized = false;
    ASSERT_TRUE(h.Loader
                    .BeginLoadScene(zone, hall.Scene.Path, h.Assets, h.Scenes, h.Preloader,
                                    AsyncZoneLoader::SceneStageFn{},
                                    [&](RuntimeWorld&, RuntimeZoneRecord&, const SmapContents&) {
                                        finalized = true;
                                        return true;
                                    },
                                    ZoneParticipation{ .Logic = true })
                    .IsValid());

    EXPECT_EQ(h.Tasks.PumpWork(), 1u);
    EXPECT_EQ(h.Tasks.DrainCompletions(), 1u);
    EXPECT_FALSE(h.World.IsZoneResident(zone));
    EXPECT_FALSE(finalized);
    EXPECT_TRUE(h.Loader.IsLoading(zone));

    EXPECT_EQ(h.Tasks.PumpWork(), 1u);
    EXPECT_EQ(h.Tasks.DrainCompletions(), 1u);
    EXPECT_TRUE(h.World.IsZoneResident(zone));
    EXPECT_TRUE(finalized);
    EXPECT_FALSE(h.Loader.IsLoading(zone));
    EXPECT_TRUE(h.Materials.Find(hall.Material.Path).IsValid())
        << "no entity shows it, and something the scene holds may still name it";
    EXPECT_FALSE(h.Scenes.Find(hall.Scene.Path).IsValid()) << "held only until the zone attached";
    EXPECT_EQ(h.Runtime.GetCurrentFrame().DiscontinuityReason, TemporalDiscontinuityReason::ZoneLoad);
}

TEST(AsyncZoneSceneLoad, WhatAZonesSceneNamesGoesWithTheZone)
{
    SceneZoneHarness h;
    const HallInMemory hall(h);
    const ZoneId zone{ 5 };
    ASSERT_TRUE(h.Loader
                    .BeginLoadScene(zone, hall.Scene.Path, h.Assets, h.Scenes, h.Preloader,
                                    AsyncZoneLoader::SceneStageFn{}, AsyncZoneLoader::SceneFinalizeFn{},
                                    ZoneParticipation{ .Logic = true })
                    .IsValid());
    ASSERT_NO_FATAL_FAILURE(h.DriveUntil([&] { return !h.Loader.IsLoading(zone); }));
    ASSERT_TRUE(h.Materials.Find(hall.Material.Path).IsValid());

    ASSERT_TRUE(h.World.RequestDetach(zone));
    h.World.FlushLifecycleRequests();
    (void)h.World.BeginResidencyProcessing();
    h.World.FinalizeResidencyProcessing();
    EXPECT_FALSE(h.Materials.Find(hall.Material.Path).IsValid());
}

TEST(AsyncZoneSceneLoad, AZoneWhoseDependenciesAreResidentAttachesAtOnce)
{
    SceneZoneHarness h;
    const HallInMemory hall(h);
    const AssetLease material = h.Assets.LoadLease(hall.Material.Path, AssetType::Material);
    ASSERT_TRUE(material.IsValid());
    const ZoneId zone{ 5 };
    ASSERT_TRUE(h.Loader
                    .BeginLoadScene(zone, hall.Scene.Path, h.Assets, h.Scenes, h.Preloader,
                                    AsyncZoneLoader::SceneStageFn{}, AsyncZoneLoader::SceneFinalizeFn{},
                                    ZoneParticipation{ .Logic = true })
                    .IsValid());

    EXPECT_EQ(h.Tasks.PumpWork(), 1u);
    EXPECT_EQ(h.Tasks.DrainCompletions(), 1u);
    EXPECT_TRUE(h.World.IsZoneResident(zone));
}

TEST(AsyncZoneSceneLoad, AMissingDependencyDoesNotHoldTheZoneBack)
{
    SceneZoneHarness h;
    SmapContents contents = MakeZoneContents();
    contents.Dependencies.push_back({ {}, "asset://materials/gone.smat" });
    std::vector<std::byte> bytes;
    ASSERT_TRUE(WriteSmap(contents, h.Serializers, bytes, nullptr));
    const AssetRef scene = RefByPath(AssetType::Scene, "asset://levels/hall.smap");
    ASSERT_TRUE(h.Registry.Register(InMemory(scene, std::move(bytes))));
    const ZoneId zone{ 5 };
    ASSERT_TRUE(h.Loader
                    .BeginLoadScene(zone, scene.Path, h.Assets, h.Scenes, h.Preloader,
                                    AsyncZoneLoader::SceneStageFn{}, AsyncZoneLoader::SceneFinalizeFn{},
                                    ZoneParticipation{ .Logic = true })
                    .IsValid());

    EXPECT_EQ(h.Tasks.PumpWork(), 1u);
    EXPECT_EQ(h.Tasks.DrainCompletions(), 1u);
    EXPECT_TRUE(h.World.IsZoneResident(zone));
}

TEST(AsyncZoneSceneLoad, ALoadCancelledWhileItsDependenciesLoadCanStartAgain)
{
    SceneZoneHarness h;
    const HallInMemory hall(h);
    const ZoneId zone{ 5 };
    int finalized = 0;
    const auto begin = [&] {
        return h.Loader.BeginLoadScene(zone, hall.Scene.Path, h.Assets, h.Scenes, h.Preloader,
                                       AsyncZoneLoader::SceneStageFn{},
                                       [&](RuntimeWorld&, RuntimeZoneRecord&, const SmapContents&) {
                                           ++finalized;
                                           return true;
                                       },
                                       ZoneParticipation{ .Logic = true });
    };

    ASSERT_TRUE(begin().IsValid());
    EXPECT_EQ(h.Tasks.PumpWork(), 1u);
    EXPECT_EQ(h.Tasks.DrainCompletions(), 1u);
    ASSERT_TRUE(h.Loader.IsLoading(zone)) << "its material is still to be read";

    EXPECT_TRUE(h.Loader.CancelLoad(zone));
    EXPECT_FALSE(h.Loader.IsLoading(zone));
    EXPECT_FALSE(h.Loader.CancelLoad(zone)) << "nothing left to cancel";

    ASSERT_TRUE(begin().IsValid());
    ASSERT_NO_FATAL_FAILURE(h.DriveUntil([&] { return !h.Loader.IsLoading(zone); }));
    EXPECT_TRUE(h.World.IsZoneResident(zone));
    EXPECT_EQ(CountMarkers(h.World, zone), 2u);
    EXPECT_EQ(finalized, 1);
}

TEST(AsyncZoneSceneLoad, ALoadCancelledWhileItIsBuiltNeverAttaches)
{
    SceneZoneHarness h(1);
    const HallInMemory hall(h);
    const ZoneId zone{ 5 };
    std::binary_semaphore building{ 0 };
    std::binary_semaphore finish{ 0 };
    std::vector<std::string> attached;
    const auto begin = [&](std::string name, AsyncZoneLoader::SceneStageFn stage) {
        return h.Loader.BeginLoadScene(zone, hall.Scene.Path, h.Assets, h.Scenes, h.Preloader, std::move(stage),
                                       [&attached, name](RuntimeWorld&, RuntimeZoneRecord&, const SmapContents&) {
                                           attached.push_back(name);
                                           return true;
                                       },
                                       ZoneParticipation{ .Logic = true });
    };

    ASSERT_TRUE(begin("cancelled",
                      [&](const SmapContents&) {
                          building.release();
                          finish.acquire();
                      })
                    .IsValid());
    building.acquire();
    EXPECT_TRUE(h.Loader.CancelLoad(zone));
    ASSERT_TRUE(begin("second", {}).IsValid());
    finish.release();
    ASSERT_NO_FATAL_FAILURE(h.DriveUntil([&] { return !h.Loader.IsLoading(zone); }));
    EXPECT_TRUE(h.World.IsZoneResident(zone));
    EXPECT_EQ(attached, std::vector<std::string>{ "second" });
}

TEST(AsyncZoneSceneLoad, ZeroThreadEndToEnd)
{
    SceneZoneHarness h;
    TempSmapScene scene(h.Registry, h.Serializers, MakeZoneContents(), "hall");

    bool finalizeHadCollision = false;
    const ZoneId zone{ 5 };
    const AsyncTaskHandle handle = h.Loader.BeginLoadScene(
        zone, scene.Path, h.Assets, h.Scenes, h.Preloader, AsyncZoneLoader::SceneStageFn{},
        [&finalizeHadCollision](RuntimeWorld&, RuntimeZoneRecord&,
                                  const SmapContents& contents) {
            finalizeHadCollision = contents.Sidecars.Collision.has_value();
            return true;
        },
        ZoneParticipation{ .Logic = true });
    ASSERT_TRUE(handle.IsValid());
    EXPECT_TRUE(h.Loader.IsLoading(zone));

    EXPECT_EQ(h.Tasks.PumpWork(), 1u);
    EXPECT_EQ(h.Tasks.DrainCompletions(), 1u);

    ASSERT_TRUE(h.World.IsZoneResident(zone));
    EXPECT_EQ(CountMarkers(h.World, zone), 2u);
    EXPECT_TRUE(finalizeHadCollision);

    // The load's scene reference was scaffolding, released once publication
    // settled; nothing else holds the entry.
    EXPECT_FALSE(h.Scenes.Find(scene.Path).IsValid());
}

TEST(AsyncZoneSceneLoad, ResidentSceneLoadsWithoutTouchingTheFile)
{
    SceneZoneHarness h;
    TempSmapScene scene(h.Registry, h.Serializers, MakeZoneContents(), "pinned");

    // Pin the scene resident, then delete the backing file: a load that still
    // succeeds provably never re-read or re-parsed it.
    AssetLease pinned = h.Assets.LoadLease(scene.Path, AssetType::Scene);
    ASSERT_TRUE(pinned.IsValid());
    std::filesystem::remove(scene.File);

    const ZoneId zone{ 6 };
    const AsyncTaskHandle handle = h.Loader.BeginLoadScene(
        zone, scene.Path, h.Assets, h.Scenes, h.Preloader, AsyncZoneLoader::SceneStageFn{},
        AsyncZoneLoader::SceneFinalizeFn{}, ZoneParticipation{ .Logic = true });
    ASSERT_TRUE(handle.IsValid());
    EXPECT_EQ(h.Tasks.PumpWork(), 1u);
    EXPECT_EQ(h.Tasks.DrainCompletions(), 1u);

    ASSERT_TRUE(h.World.IsZoneResident(zone));
    EXPECT_EQ(CountMarkers(h.World, zone), 2u);

    // The pin still holds the entry; the load's own reference is gone.
    EXPECT_TRUE(h.Scenes.Find(scene.Path).IsValid());
    pinned.Reset();
    EXPECT_FALSE(h.Scenes.Find(scene.Path).IsValid());
}

TEST(AsyncZoneSceneLoad, MissingSceneFileRecordsABuildFailure)
{
    SceneZoneHarness h;
    EXPECT_TRUE(h.Registry.Register(AssetRecord{
        .Type = AssetType::Scene,
        .SourceKind = AssetSourceKind::File,
        .Path = "asset://levels/gone.smap",
        .Content = LooseFile("does/not/exist.smap"),
    }));

    const ZoneId zone{ 7 };
    const AsyncTaskHandle handle = h.Loader.BeginLoadScene(
        zone, "asset://levels/gone.smap", h.Assets, h.Scenes, h.Preloader,
        AsyncZoneLoader::SceneStageFn{}, AsyncZoneLoader::SceneFinalizeFn{},
        ZoneParticipation{ .Logic = true });
    ASSERT_TRUE(handle.IsValid());
    EXPECT_EQ(h.Tasks.PumpWork(), 1u);
    EXPECT_EQ(h.Tasks.DrainCompletions(), 1u);

    EXPECT_FALSE(h.World.IsZoneResident(zone));
    const ZoneLoadFailure* failure = h.Loader.FindFailure(zone);
    ASSERT_NE(failure, nullptr);
    EXPECT_EQ(failure->Stage, ZoneLoadStage::Build);
    EXPECT_FALSE(h.Loader.IsLoading(zone));
}

TEST(AsyncZoneSceneLoad, ThreadedLoadsShareOneResidentSceneAcrossZones)
{
    SceneZoneHarness h(1);
    TempSmapScene scene(h.Registry, h.Serializers, MakeZoneContents(), "shared");

    // Pinned resident up front: both loads read the one shared payload from
    // their task threads while the owner thread keeps working the cache.
    AssetLease pinned = h.Assets.LoadLease(scene.Path, AssetType::Scene);
    ASSERT_TRUE(pinned.IsValid());

    const ZoneId first{ 21 };
    const ZoneId second{ 22 };
    ASSERT_TRUE(h.Loader
                    .BeginLoadScene(first, scene.Path, h.Assets, h.Scenes, h.Preloader,
                                    AsyncZoneLoader::SceneStageFn{},
                                    AsyncZoneLoader::SceneFinalizeFn{},
                                    ZoneParticipation{ .Logic = true })
                    .IsValid());
    ASSERT_TRUE(h.Loader
                    .BeginLoadScene(second, scene.Path, h.Assets, h.Scenes, h.Preloader,
                                    AsyncZoneLoader::SceneStageFn{},
                                    AsyncZoneLoader::SceneFinalizeFn{},
                                    ZoneParticipation{ .Logic = true })
                    .IsValid());

    ASSERT_NO_FATAL_FAILURE(
        h.DriveUntil([&] { return h.World.IsZoneResident(first) && h.World.IsZoneResident(second); }));

    EXPECT_EQ(CountMarkers(h.World, first), 2u);
    EXPECT_EQ(CountMarkers(h.World, second), 2u);
    pinned.Reset();
    EXPECT_FALSE(h.Scenes.Find(scene.Path).IsValid());
}

TEST(AsyncZoneSceneLoad, UnresolvedPathRefusesUpFront)
{
    SceneZoneHarness h;
    const ZoneId zone{ 8 };
    const AsyncTaskHandle handle = h.Loader.BeginLoadScene(
        zone, "asset://levels/never_registered.smap", h.Assets, h.Scenes, h.Preloader,
        AsyncZoneLoader::SceneStageFn{}, AsyncZoneLoader::SceneFinalizeFn{},
        ZoneParticipation{ .Logic = true });

    EXPECT_FALSE(handle.IsValid());
    EXPECT_FALSE(h.Loader.IsLoading(zone));
    const ZoneLoadFailure* failure = h.Loader.FindFailure(zone);
    ASSERT_NE(failure, nullptr);
    EXPECT_EQ(failure->Stage, ZoneLoadStage::Build);
}
