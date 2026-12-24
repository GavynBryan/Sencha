#include "../support/CapturedLog.h"
#include "../support/CookedWorld.h"
#include "../support/NavigationSettingsFixture.h"
#include "../support/ReadBytes.h"
#include "../support/LooseContent.h"

#include <gtest/gtest.h>

#include "document/DocumentCook.h"
#include "CookedSmapReaders.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/WorldCook.h"
#include "scene_source/Json5Parser.h"
#include "scene_source/Json5Writer.h"
#include "document/WorldDocument.h"
#include "document/EditorScene.h"
#include "document/commands/MoveEntitiesToZoneCommand.h"

#include <assets/probes/ProbeVolumeFormat.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/RuntimeAssets.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <assets/static_mesh/MeshSerializer.h>
#include <assets/texture/TextureLoader.h>
#include <core/assets/AssetKindRegistry.h>
#include <core/assets/AssetRegistry.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <math/HalfFloat.h>
#include <core/logging/LoggingProvider.h>
#include <navigation/NavLinkComponent.h>
#include <render/IrradianceVolumeComponent.h>
#include <render/PointLightComponent.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/identity/PersistentIdComponent.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/WorldConnectionComponents.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

namespace fs = std::filesystem;

namespace
{

std::string ReadFileText(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

class WorldCookTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        Root = fs::temp_directory_path()
            / ("sencha_worldcook_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        fs::remove_all(Root);
        fs::create_directories(Root / "materials/dev");
        std::ofstream(Root / "materials/dev/gray.smat", std::ios::trunc) << "{}";
    }

    void TearDown() override
    {
        std::error_code ec;
        fs::remove_all(Root, ec);
    }

    [[nodiscard]] std::string WorldPath() const { return (Root / "test.sworld").string(); }

    [[nodiscard]] static std::string ReadFile(const fs::path& path) { return ReadFileText(path); }

    // Rewrites a saved zone file through the scene-source layer, standing in
    // for content the editor cannot author: a file that predates persistent
    // identity, or one whose ids were written by hand.
    static void EditSavedScene(const fs::path& path,
                               const std::function<void(Json5Value&)>& edit)
    {
        Json5ParseError error;
        auto root = Json5Parse(ReadFile(path), &error);
        ASSERT_TRUE(root.has_value()) << path.generic_string() << ": " << error.Message;
        edit(*root);
        std::ofstream(path, std::ios::binary | std::ios::trunc) << Json5Write(*root);
    }

    static void StripPersistentIds(Json5Value& root)
    {
        // Identity lives at record level in .sscene.
        if (Json5Value* entities = root.FindMutable("entities"))
            for (Json5Value& record : entities->Elements)
                std::erase_if(record.Members, [](const Json5Value::Member& member)
                              { return member.first == "id"; });
    }

    LoggingProvider Logging;   // sink-less: silent
    fs::path Root;
};

} // namespace

TEST_F(WorldCookTest, CooksTwoZoneWorldToCookedManifest)
{
    ZoneId first{};
    ZoneId second{};
    {
        WorldDocument world(Logging);
        world.NewWorld("TestWorld");
        first = world.Manifest().Zones[0].Id;
        second = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
        ASSERT_TRUE(world.SetZoneBounds(second,
            Aabb3d::FromMinMax(Vec3d{ 24, 0, -5 }, Vec3d{ 40, 4, 5 })));
        world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
        ASSERT_TRUE(world.SetFocusZone(second));
        world.FocusDocument().GetScene().CreateBrush(Vec3d{ 32, 0, 0 });
        ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

        const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);
        ASSERT_TRUE(cooked.Success) << cooked.Error;
        EXPECT_EQ(cooked.ZoneCount, 2u);

        const WorldPartitionManifest manifest = ReadCookedWorld(cooked.CookedManifestPath);
        ASSERT_EQ(manifest.Zones.size(), 2u);
        for (const ZoneHeader& zone : manifest.Zones)
        {
            EXPECT_NE(zone.CookedContentHash, 0u);
            EXPECT_TRUE(zone.CookedSceneRef.IsValid());
            EXPECT_TRUE(fs::exists(CookedSceneFile(Root, zone.CookedSceneRef)));
        }
        EXPECT_EQ(manifest.Zones[0].Id, first);
        EXPECT_EQ(manifest.Zones[1].Id, second);

        // What a game finds of it, which looks nowhere but in the content manifest.
        AssetRegistry game(Logging);
        ASSERT_EQ(MountContentRoot(ResolveContentRoot(Root), game, BuiltinAssetKindRegistry(), Logging).Error, "");
        EXPECT_NE(game.FindByPath("asset://worlds/test.swmap"), nullptr);
        for (const ZoneHeader& zone : manifest.Zones)
            EXPECT_NE(game.FindByPath(zone.CookedSceneRef.Path), nullptr) << zone.CookedSceneRef.Path;
    }
}

// §3 at the world level: SaveWorld lands zone files on disk, then every open
// document that places one of them re-projects from the fresh content.
TEST_F(WorldCookTest, SavingAZoneReprojectsTheZoneThatPlacesIt)
{
    WorldDocument world(Logging);
    world.SetContentRoots({ Root });
    world.NewWorld("TestWorld");
    const ZoneId prefabZone = world.Manifest().Zones[0].Id;
    const ZoneId hostZone = world.AddZone(world.Manifest().Graphs[0].Id, "Host");
    ASSERT_TRUE(world.SetZoneBounds(hostZone,
        Aabb3d::FromMinMax(Vec3d{ 24, 0, -5 }, Vec3d{ 40, 4, 5 })));

    // The prefab zone: one light. Saved once so the host can resolve it.
    const EntityId light =
        world.FocusDocument().GetScene().CreateEntity(Vec3d{ 0, 2, 0 });
    PointLightComponent lamp{};
    lamp.Range = 3.0f;
    world.FocusDocument().GetScene().GetRegistry().Components.AddComponent(
        light, lamp);
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));
    const std::string prefabRef = world.Manifest().Zones[0].SceneRef;

    // The host zone places it.
    ASSERT_TRUE(world.SetFocusZone(hostZone));
    std::string placeError;
    const SceneInstanceId placed = world.FocusDocument().PlaceSceneInstance(
        "asset://" + prefabRef, Transform3f::Identity(), {}, &placeError);
    ASSERT_TRUE(placed.IsValid()) << placeError;
    const auto hostLightRange = [&]() -> float
    {
        for (EntityId entity : world.FocusDocument().GetScene().GetAllEntities())
            if (const auto* projected =
                    world.FocusDocument().GetRegistry()
                        .Components.TryGet<PointLightComponent>(entity))
                return projected->Range;
        return -1.0f;
    };
    ASSERT_EQ(hostLightRange(), 3.0f);

    // Edit the prefab zone and save the world: the host must show the new
    // value without a reload.
    ASSERT_TRUE(world.SetFocusZone(prefabZone));
    world.FocusDocument().GetScene().GetRegistry()
        .Components.TryGet<PointLightComponent>(light)->Range = 9.0f;
    world.FocusDocument().MarkDirty();
    ASSERT_TRUE(world.SetFocusZone(hostZone));
    ASSERT_TRUE(world.SaveWorld());

    EXPECT_EQ(hostLightRange(), 9.0f)
        << "the placing zone did not re-project after its source saved";
}

TEST_F(WorldCookTest, RefusesGateBindingToMissingDock)
{
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");
    EditorDocument& worldScene = world.WorldSceneDocument();
    const EntityId gate = worldScene.GetScene().CreateEntity(Vec3d{});
    worldScene.GetScene().GetRegistry().Components.AddComponent(
        gate, DockGateBinding{ DockId{ 0xdead } });
    worldScene.MarkDirty();
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);
    EXPECT_FALSE(cooked.Success);
    EXPECT_NE(cooked.Error.find("references missing dock"), std::string::npos);
}

TEST_F(WorldCookTest, RefusesGateBindingInAnUnopenedZone)
{
    // Live validation only sees open zones, so the bad binding is authored,
    // saved, and then reached through a fresh load that leaves its zone closed.
    ZoneId second{};
    {
        WorldDocument world(Logging);
        world.NewWorld("TestWorld");
        const ZoneId first = world.Manifest().Zones[0].Id;
        second = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
        ASSERT_TRUE(world.SetZoneBounds(second,
            Aabb3d::FromMinMax(Vec3d{ 24, 0, -5 }, Vec3d{ 40, 4, 5 })));
        ASSERT_TRUE(world.SetFocusZone(second));
        const EntityId gate = world.FocusDocument().GetScene().CreateEntity(
            Vec3d{ 32, 0, 0 });
        world.FocusDocument().GetScene().GetRegistry().Components.AddComponent(
            gate, DockGateBinding{ DockId{ 0xdead } });
        world.FocusDocument().MarkDirty();
        // Focus back before saving: the reload restores the recorded focus, and
        // the zone under test has to come back closed.
        ASSERT_TRUE(world.SetFocusZone(first));
        ASSERT_TRUE(world.SaveWorldAs(WorldPath()));
    }

    WorldDocument reloaded(Logging);
    ASSERT_TRUE(reloaded.LoadWorld(WorldPath()));
    if (reloaded.IsZoneOpen(second))
    {
        ASSERT_TRUE(reloaded.UnloadZone(second));
    }
    ASSERT_FALSE(reloaded.IsZoneOpen(second))
        << "the zone under test must be closed, or live validation covers it";

    const WorldCookResult cooked = CookWorld(reloaded, Root, 16.0, Logging, nullptr);
    EXPECT_FALSE(cooked.Success);
    EXPECT_NE(cooked.Error.find("references missing dock"), std::string::npos)
        << cooked.Error;
    EXPECT_NE(cooked.Error.find("Second"), std::string::npos) << cooked.Error;
}

TEST_F(WorldCookTest, RefusesLiveWorldValidationErrors)
{
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");
    const ZoneId second = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
    ASSERT_TRUE(world.SetZoneBounds(second,
        Aabb3d::FromMinMax(Vec3d{}, Vec3d{})));
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);
    EXPECT_FALSE(cooked.Success);
    EXPECT_NE(cooked.Error.find("partition.zone.bounds_invalid"), std::string::npos);
}

TEST_F(WorldCookTest, RecookWithoutEditsIsByteIdenticalAndEditsChangeOneHash)
{
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");
    const ZoneId second = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
    ASSERT_TRUE(world.SetZoneBounds(second,
        Aabb3d::FromMinMax(Vec3d{ 24, 0, -5 }, Vec3d{ 40, 4, 5 })));
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    ASSERT_TRUE(world.SetFocusZone(second));
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 32, 0, 0 });
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    const WorldCookResult firstCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(firstCook.Success) << firstCook.Error;
    const WorldPartitionManifest before = ReadCookedWorld(firstCook.CookedManifestPath);

    std::vector<std::string> artifactsBefore;
    for (const ZoneHeader& zone : before.Zones)
        artifactsBefore.push_back(ReadFile(CookedSceneFile(Root, zone.CookedSceneRef)));

    // No edits: identical zone artifacts (id stability) and identical hashes.
    const WorldCookResult secondCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(secondCook.Success) << secondCook.Error;
    const WorldPartitionManifest unchanged = ReadCookedWorld(secondCook.CookedManifestPath);
    for (size_t i = 0; i < unchanged.Zones.size(); ++i)
    {
        EXPECT_EQ(unchanged.Zones[i].CookedContentHash, before.Zones[i].CookedContentHash);
        EXPECT_EQ(unchanged.Zones[i].CookedSceneRef.Path, before.Zones[i].CookedSceneRef.Path);
        EXPECT_EQ(ReadFile(CookedSceneFile(Root, unchanged.Zones[i].CookedSceneRef)), artifactsBefore[i]);
    }

    // Edit the second zone only: its hash changes, the first zone's does not.
    // Editor commands set the dirty flag; a direct scene mutation must mark it
    // so the save actually rewrites the zone scene.
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 40, 0, 0 });
    world.FocusDocument().MarkDirty();
    ASSERT_TRUE(world.SaveWorld());
    const WorldCookResult thirdCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(thirdCook.Success) << thirdCook.Error;
    const WorldPartitionManifest edited = ReadCookedWorld(thirdCook.CookedManifestPath);

    EXPECT_EQ(edited.Zones[0].CookedContentHash, before.Zones[0].CookedContentHash);
    EXPECT_NE(edited.Zones[1].CookedContentHash, before.Zones[1].CookedContentHash);
    EXPECT_EQ(edited.Zones[0].CookedSceneRef.Path, before.Zones[0].CookedSceneRef.Path);
    EXPECT_NE(edited.Zones[1].CookedSceneRef.Path, before.Zones[1].CookedSceneRef.Path);
    EXPECT_EQ(ReadFile(CookedSceneFile(Root, edited.Zones[0].CookedSceneRef)), artifactsBefore[0]);
}

TEST_F(WorldCookTest, CookReflectsCrossZoneMove)
{
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");
    const ZoneId second = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
    ASSERT_TRUE(world.SetZoneBounds(second,
        Aabb3d::FromMinMax(Vec3d{ 24, 0, -5 }, Vec3d{ 40, 4, 5 })));
    ASSERT_TRUE(world.LoadZone(second));
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    // Far from the first brush: its geometry cooks to its own cell, so the move
    // shifts exactly one cell entity between the zones' cooked scenes.
    const EntityId moving = world.FocusDocument().GetScene().CreateBrush(Vec3d{ 777, 0, 0 });
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    const auto cookedEntityCount = [this](const AssetRef& scene)
    { return ReadCookedScene(CookedSceneFile(Root, scene)).Entities.size(); };

    const WorldCookResult before = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(before.Success) << before.Error;
    const WorldPartitionManifest beforeManifest = ReadCookedWorld(before.CookedManifestPath);
    EXPECT_EQ(cookedEntityCount(beforeManifest.Zones[0].CookedSceneRef), 2u);
    EXPECT_EQ(cookedEntityCount(beforeManifest.Zones[1].CookedSceneRef), 0u);

    const EntityId entities[] = { moving };
    MoveEntitiesToZoneCommand move(entities, world.FocusDocument(),
                                   *world.ZoneDocument(second));
    move.Execute();
    ASSERT_TRUE(world.SaveWorld());

    const WorldCookResult after = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(after.Success) << after.Error;
    const WorldPartitionManifest afterManifest = ReadCookedWorld(after.CookedManifestPath);

    // Both zones changed content, and the moved geometry crossed over.
    EXPECT_NE(afterManifest.Zones[0].CookedContentHash, beforeManifest.Zones[0].CookedContentHash);
    EXPECT_NE(afterManifest.Zones[1].CookedContentHash, beforeManifest.Zones[1].CookedContentHash);
    EXPECT_EQ(cookedEntityCount(afterManifest.Zones[0].CookedSceneRef), 1u);
    EXPECT_EQ(cookedEntityCount(afterManifest.Zones[1].CookedSceneRef), 1u);
}

TEST_F(WorldCookTest, AZoneResolvesThePrefabItPlaces)
{
    {
        EditorDocument prefab(Logging);
        prefab.SetContentRoots({ Root });
        const EntityId light = prefab.GetScene().CreateEntity(Vec3d{ 0, 2, 0 });
        PointLightComponent lamp{};
        lamp.Intensity = 7.0f;
        prefab.GetScene().GetRegistry().Components.AddComponent(light, lamp);
        fs::create_directories(Root / "prefabs");
        ASSERT_TRUE(prefab.SaveAs((Root / "prefabs/lamp.sscene").generic_string()));
    }

    WorldDocument world(Logging);
    world.SetContentRoots({ Root });
    world.NewWorld("TestWorld");
    std::string placeError;
    ASSERT_TRUE(world.FocusDocument().PlaceSceneInstance(
        "asset://prefabs/lamp.sscene", Transform3f::Identity(), {}, &placeError)
                    .IsValid()) << placeError;
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(cooked.Success) << cooked.Error;

    const WorldPartitionManifest manifest = ReadCookedWorld(cooked.CookedManifestPath);
    ASSERT_EQ(manifest.Zones.size(), 1u);
    const SmapContents zone = ReadCookedScene(CookedSceneFile(Root, manifest.Zones[0].CookedSceneRef));
    const std::optional<JsonValue> lamp = FindFirstCookedComponent(zone, "PointLight");
    ASSERT_TRUE(lamp.has_value()) << "the placed prefab's light did not cook into the zone";
    const JsonValue* intensity = lamp->Find("intensity");
    ASSERT_NE(intensity, nullptr);
    EXPECT_FLOAT_EQ(static_cast<float>(intensity->AsNumber()), 7.0f);
}

TEST_F(WorldCookTest, CooksWorldSceneBesideZones)
{
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    world.WorldSceneDocument().GetScene().CreateBrush(Vec3d{ 64, 0, 0 });
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(cooked.Success) << cooked.Error;

    const WorldPartitionManifest manifest = ReadCookedWorld(cooked.CookedManifestPath);
    EXPECT_EQ(manifest.WorldSceneRef, "levels/test_world.sscene");
    ASSERT_TRUE(manifest.CookedWorldSceneRef.IsValid());
    EXPECT_NE(manifest.CookedWorldContentHash, 0u);
    EXPECT_TRUE(fs::exists(CookedSceneFile(Root, manifest.CookedWorldSceneRef)));
}

TEST_F(WorldCookTest, WorldSceneRecookIsByteIdenticalAndEditChangesOnlyItsHash)
{
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    world.WorldSceneDocument().GetScene().CreateBrush(Vec3d{ 64, 0, 0 });
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    const WorldCookResult firstCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(firstCook.Success) << firstCook.Error;
    const WorldPartitionManifest before = ReadCookedWorld(firstCook.CookedManifestPath);
    const std::string artifactBefore = ReadFile(CookedSceneFile(Root, before.CookedWorldSceneRef));

    // No edits: byte-identical world scene artifact, identical hash.
    const WorldCookResult secondCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(secondCook.Success) << secondCook.Error;
    const WorldPartitionManifest unchanged = ReadCookedWorld(secondCook.CookedManifestPath);
    EXPECT_EQ(unchanged.CookedWorldContentHash, before.CookedWorldContentHash);
    EXPECT_EQ(ReadFile(CookedSceneFile(Root, unchanged.CookedWorldSceneRef)), artifactBefore);

    // A world-scene edit changes its own hash and no zone's.
    world.WorldSceneDocument().GetScene().CreateBrush(Vec3d{ 96, 0, 0 });
    world.WorldSceneDocument().MarkDirty();
    ASSERT_TRUE(world.SaveWorld());
    const WorldCookResult thirdCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(thirdCook.Success) << thirdCook.Error;
    const WorldPartitionManifest edited = ReadCookedWorld(thirdCook.CookedManifestPath);

    EXPECT_NE(edited.CookedWorldContentHash, before.CookedWorldContentHash);
    ASSERT_EQ(edited.Zones.size(), before.Zones.size());
    for (size_t i = 0; i < edited.Zones.size(); ++i)
        EXPECT_EQ(edited.Zones[i].CookedContentHash, before.Zones[i].CookedContentHash);
}

namespace
{
// Sum of every c0 (ambient) coefficient across all channels of the first
// cooked probe volume: a scalar brightness proxy for occlusion assertions.
double ProbeC0Sum(const std::filesystem::path& cookedScenePath)
{
    std::string probePath = cookedScenePath.generic_string();
    constexpr std::string_view cookedSuffix = ".smap";
    EXPECT_TRUE(probePath.ends_with(cookedSuffix));
    probePath.resize(probePath.size() - cookedSuffix.size());
    probePath += "/probes.sprobe";

    ProbeVolumeFile file;
    EXPECT_TRUE(DecodeProbeVolumeFile(ReadBytes(probePath), file, nullptr)) << probePath;
    EXPECT_FALSE(file.Volumes.empty());

    double sum = 0.0;
    for (std::size_t i = 0; i < file.Volumes[0].ShHalf.size(); ++i)
        if (i % kProbeShCoefficients == kProbeShCoefficients - 1)
            sum += HalfToFloat(file.Volumes[0].ShHalf[i]);
    return sum;
}
} // namespace

TEST_F(WorldCookTest, NeighborZoneGeometryOccludesTheProbeBake)
{
    // Zone A authors a floor and a probe volume above it; zone B authors a
    // slab directly over the volume. Standalone, A's probes see open sky;
    // in the world cook, B's slab joins A's occlusion set through the halo.
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");
    const ZoneId second = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 },
                                                 Vec3d{ 4.0, 0.25, 4.0 });
    const EntityId volumeEntity =
        world.FocusDocument().GetScene().CreateEntity(Vec3d{ 0, 2, 0 });
    IrradianceVolumeComponent volume{};
    volume.HalfExtents = Vec3d(2.0f, 1.0f, 2.0f);
    volume.CellSize = 1.0f;
    world.FocusDocument().GetScene().GetRegistry().Components.AddComponent(
        volumeEntity, volume);
    ASSERT_TRUE(world.SetFocusZone(second));
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 6, 0 },
                                                 Vec3d{ 4.0, 0.25, 4.0 });
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    LightingCookParams params;
    params.Probe.SkyColor = Vec3d(1.0f, 1.0f, 1.0f);
    params.Probe.GroundColor = Vec3d(0.2f, 0.2f, 0.2f);

    const fs::path zoneScene =
        world.ResolveScenePath(world.Manifest().Zones[0].SceneRef);
    const DocumentCookResult standalone =
        CookDocument(zoneScene, Root, 16.0, &Logging, nullptr, params);
    ASSERT_TRUE(standalone.Success) << standalone.Error;
    const double open = ProbeC0Sum(standalone.CookedScenePath);
    ASSERT_GT(open, 0.0);

    // The halo changes the cook hash, so the world manifest switches this zone
    // to a different content-addressed artifact generation.
    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr, params);
    ASSERT_TRUE(cooked.Success) << cooked.Error;
    const WorldPartitionManifest manifest = ReadCookedWorld(cooked.CookedManifestPath);
    ASSERT_TRUE(manifest.Zones[0].CookedSceneRef.IsValid());
    const double blocked = ProbeC0Sum(CookedSceneFile(Root, manifest.Zones[0].CookedSceneRef));

    EXPECT_GT(blocked, 0.0);
    EXPECT_LT(blocked, open * 0.9);
}

TEST_F(WorldCookTest, NeighborEditRestalesOnlyZonesWithinBakeReach)
{
    // Zone A has bake work (a probe volume), so neighbor halos fold into its
    // cook hash. "Near" sits within the default 100-unit bake reach; "Far"
    // sits beyond it.
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");
    const ZoneId near = world.AddZone(world.Manifest().Graphs[0].Id, "Near");
    const ZoneId far = world.AddZone(world.Manifest().Graphs[0].Id, "Far");
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 },
                                                 Vec3d{ 4.0, 0.25, 4.0 });
    const EntityId volumeEntity =
        world.FocusDocument().GetScene().CreateEntity(Vec3d{ 0, 2, 0 });
    IrradianceVolumeComponent volume{};
    volume.HalfExtents = Vec3d(2.0f, 1.0f, 2.0f);
    volume.CellSize = 1.0f;
    world.FocusDocument().GetScene().GetRegistry().Components.AddComponent(
        volumeEntity, volume);
    ASSERT_TRUE(world.SetFocusZone(near));
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 10, 0, 0 });
    ASSERT_TRUE(world.SetFocusZone(far));
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 500, 0, 0 });
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    const WorldCookResult firstCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(firstCook.Success) << firstCook.Error;
    const WorldPartitionManifest before = ReadCookedWorld(firstCook.CookedManifestPath);

    // An edit beyond reach: the probe zone's hash must not move.
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 505, 0, 0 });
    world.FocusDocument().MarkDirty();
    ASSERT_TRUE(world.SaveWorld());
    const WorldCookResult farCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(farCook.Success) << farCook.Error;
    const WorldPartitionManifest afterFar = ReadCookedWorld(farCook.CookedManifestPath);
    EXPECT_EQ(afterFar.Zones[0].CookedContentHash, before.Zones[0].CookedContentHash);
    EXPECT_NE(afterFar.Zones[2].CookedContentHash, before.Zones[2].CookedContentHash);

    // An edit within reach: the probe zone recooks against the new halo.
    ASSERT_TRUE(world.SetFocusZone(near));
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 12, 0, 0 });
    world.FocusDocument().MarkDirty();
    ASSERT_TRUE(world.SaveWorld());
    const WorldCookResult nearCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(nearCook.Success) << nearCook.Error;
    const WorldPartitionManifest afterNear = ReadCookedWorld(nearCook.CookedManifestPath);
    EXPECT_NE(afterNear.Zones[0].CookedContentHash, afterFar.Zones[0].CookedContentHash);
    EXPECT_NE(afterNear.Zones[1].CookedContentHash, before.Zones[1].CookedContentHash);
}

TEST_F(WorldCookTest, RefusesDirtyWorldScene)
{
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    world.WorldSceneDocument().MarkDirty();
    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);

    EXPECT_FALSE(cooked.Success);
    EXPECT_NE(cooked.Error.find("world scene"), std::string::npos);
}

TEST_F(WorldCookTest, RefusesDirtyZoneDocuments)
{
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    world.FocusDocument().MarkDirty();
    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);

    EXPECT_FALSE(cooked.Success);
    EXPECT_NE(cooked.Error.find("unsaved"), std::string::npos);
}

TEST_F(WorldCookTest, RefusesDuplicatePersistentIdsAcrossZones)
{
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");
    const ZoneId second = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
    ASSERT_TRUE(world.SetZoneBounds(second,
        Aabb3d::FromMinMax(Vec3d{ 24, 0, -5 }, Vec3d{ 40, 4, 5 })));

    const EntityId original =
        world.FocusDocument().GetScene().CreateEntity(Vec3d{ 0, 0, 0 });
    const PersistentIdComponent* originalId =
        world.FocusDocument().GetRegistry().Components.TryGet<PersistentIdComponent>(
            original);
    ASSERT_NE(originalId, nullptr);
    ASSERT_TRUE(originalId->Id.IsValid());

    // The editor cannot author this state: it models a .level file duplicated
    // by hand, whose entities keep their source ids. Written straight into the
    // registry because EditorScene refuses to mint a collision.
    const PersistentEntityId duplicated = originalId->Id;
    ASSERT_TRUE(world.SetFocusZone(second));
    const EntityId copy =
        world.FocusDocument().GetScene().CreateEntity(Vec3d{ 32, 0, 0 });
    world.FocusDocument().GetScene().GetRegistry().Components
        .TryGet<PersistentIdComponent>(copy)->Id = duplicated;
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);
    EXPECT_FALSE(cooked.Success);
    EXPECT_NE(cooked.Error.find("duplicate persistent entity id"), std::string::npos)
        << cooked.Error;
    EXPECT_NE(cooked.Error.find("Second"), std::string::npos) << cooked.Error;
}

namespace
{
// Builds a two-zone world, saves it, and returns the second zone's scene ref.
// The second zone is the one under test because the reload restores focus to
// the first, leaving the second closed — and only a closed zone reaches cook's
// own document load.
struct ClosedZoneWorld
{
    ZoneId Closed;
    std::string SceneRef;
};
} // namespace

TEST_F(WorldCookTest, RefusesAZoneWithoutPersistentIdentity)
{
    // A closed zone whose file carries no identity. Cook loads closed zones
    // itself, and that load now refuses malformed content instead of minting
    // ids the source never recorded.
    ClosedZoneWorld setup;
    {
        WorldDocument world(Logging);
        world.NewWorld("TestWorld");
        const ZoneId first = world.Manifest().Zones[0].Id;
        world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
        setup.Closed = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
        ASSERT_TRUE(world.SetZoneBounds(setup.Closed,
            Aabb3d::FromMinMax(Vec3d{ 24, 0, -5 }, Vec3d{ 40, 4, 5 })));
        ASSERT_TRUE(world.SetFocusZone(setup.Closed));
        world.FocusDocument().GetScene().CreateBrush(Vec3d{ 32, 0, 0 });
        ASSERT_TRUE(world.SetFocusZone(first));
        ASSERT_TRUE(world.SaveWorldAs(WorldPath()));
        setup.SceneRef = world.Manifest().Zones[1].SceneRef;
    }
    ASSERT_FALSE(setup.SceneRef.empty());

    // Record the zone as closed while its file is still well-formed; a zone that
    // comes back open would be refused by the editor load instead.
    {
        WorldDocument settle(Logging);
        ASSERT_TRUE(settle.LoadWorld(WorldPath()));
        if (settle.IsZoneOpen(setup.Closed))
        {
            ASSERT_TRUE(settle.UnloadZone(setup.Closed));
        }
        ASSERT_TRUE(settle.SaveWorld());
    }
    EditSavedScene(Root / setup.SceneRef, StripPersistentIds);

    WorldDocument reloaded(Logging);
    ASSERT_TRUE(reloaded.LoadWorld(WorldPath()));
    ASSERT_FALSE(reloaded.IsZoneOpen(setup.Closed))
        << "the zone under test must be closed, or the editor load covers it";

    const WorldCookResult cooked = CookWorld(reloaded, Root, 16.0, Logging, nullptr);
    EXPECT_FALSE(cooked.Success);
    EXPECT_NE(cooked.Error.find("could not load"), std::string::npos) << cooked.Error;
    EXPECT_NE(cooked.Error.find("Second"), std::string::npos) << cooked.Error;
}

TEST_F(WorldCookTest, RefusesReservedRuntimeNamespaceIds)
{
    // Bit 63 belongs to the runtime allocator, so no editor mint produces one
    // and a file carrying one is refused at document load before the cook sees
    // it. The cook gate covers live registry state that never crossed a load,
    // modelled here by writing the id straight into the world scene.
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    EditorDocument& worldScene = world.WorldSceneDocument();
    const EntityId entity = worldScene.GetScene().CreateEntity(Vec3d{});
    worldScene.MarkDirty();
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    worldScene.GetScene().GetRegistry().Components
        .TryGet<PersistentIdComponent>(entity)->Id =
            PersistentEntityId{ PersistentEntityIdRuntimeBit | 0x5678 };

    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);
    EXPECT_FALSE(cooked.Success);
    EXPECT_NE(cooked.Error.find("reserved runtime namespace"), std::string::npos)
        << cooked.Error;
}

TEST_F(WorldCookTest, RefusesAZoneWithTheIdASceneLevelOrAWorldSceneHolds)
{
    for (const ZoneId reserved : { kSceneLevelZone, kWorldSceneZone })
    {
        WorldDocument world(Logging);
        world.NewWorld("TestWorld");
        world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
        ASSERT_TRUE(world.SaveWorldAs(WorldPath()));
        world.Manifest().Zones[0].Id = reserved;

        const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);
        EXPECT_FALSE(cooked.Success);
        EXPECT_NE(cooked.Error.find("is reserved"), std::string::npos) << cooked.Error;
    }
}

TEST_F(WorldCookTest, CookedSceneCarriesAuthoredIdsAndGeneratedEntitiesCarryNone)
{
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");

    // One brush (cooks into a generated cell mesh) and one plain authored
    // entity (passes through with its identity).
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    const EntityId authored =
        world.FocusDocument().GetScene().CreateEntity(Vec3d{ 2, 0, 0 });
    const PersistentIdComponent* authoredId =
        world.FocusDocument().GetRegistry().Components.TryGet<PersistentIdComponent>(
            authored);
    ASSERT_NE(authoredId, nullptr);
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(cooked.Success) << cooked.Error;

    const WorldPartitionManifest manifest = ReadCookedWorld(cooked.CookedManifestPath);
    ASSERT_FALSE(manifest.Zones.empty());
    const SmapContents scene =
        ReadCookedScene(CookedSceneFile(Root, manifest.Zones[0].CookedSceneRef));

    bool sawAuthoredId = false;
    std::size_t withoutId = 0;
    for (const SmapEntityRecord& record : scene.Entities)
    {
        if (!record.Persistent.IsValid())
        {
            ++withoutId;
            continue;
        }
        sawAuthoredId = sawAuthoredId || record.Persistent == authoredId->Id;
    }
    EXPECT_TRUE(sawAuthoredId)
        << "the authored entity's id must cook through verbatim";
    EXPECT_GT(withoutId, 0u)
        << "cook-generated entities (cell meshes) must not carry identity";
}

namespace
{
// Two zones well apart, an aperture standing in each, and a world link naming
// both: the smallest world a spatial link cooks from.
struct LinkedWorld
{
    ZoneId First{};
    ZoneId Second{};
    PersistentEntityId ApertureA{};
    PersistentEntityId ApertureB{};
    EntityId LinkEntity{};
};

PersistentEntityId PlaceAperture(EditorDocument& document, const Transform3f& frame)
{
    EditorScene& scene = document.GetScene();
    const EntityId entity = scene.CreateEntity(frame.Position);
    scene.SetWorldTransform(entity, frame);
    scene.GetRegistry().Components.AddComponent(entity, LinkAperture{});
    scene.RefreshDerivedTransforms();
    document.MarkDirty();
    return scene.PersistentIdOf(entity);
}

LinkedWorld AuthorLinkedWorld(WorldDocument& world, std::optional<PersistentEntityId> endpointB = std::nullopt)
{
    LinkedWorld linked;
    world.NewWorld("TestWorld");
    linked.First = world.Manifest().Zones[0].Id;
    linked.Second = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
    EXPECT_TRUE(world.SetZoneBounds(linked.First, Aabb3d::FromMinMax(Vec3d{ -8, 0, -8 }, Vec3d{ 8, 4, 8 })));
    EXPECT_TRUE(world.SetZoneBounds(linked.Second, Aabb3d::FromMinMax(Vec3d{ 24, 0, -5 }, Vec3d{ 40, 4, 5 })));
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    linked.ApertureA = PlaceAperture(world.FocusDocument(), Transform3f{ Vec3d{ 0, 2, 0 }, Quatf::Identity(), Vec3d::One() });
    EXPECT_TRUE(world.SetFocusZone(linked.Second));
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 32, 0, 0 });
    linked.ApertureB = PlaceAperture(world.FocusDocument(),
                                     Transform3f{ Vec3d{ 32, 2, 0 },
                                                  Quatf::FromAxisAngle(Vec3d::Up(), 1.57079633f), Vec3d::One() });

    EditorDocument& worldScene = world.WorldSceneDocument();
    linked.LinkEntity = worldScene.GetScene().CreateEntity(Vec3d{});
    WorldLink link;
    link.Id = world.MintLinkId();
    link.ZoneA = linked.First;
    link.ZoneB = linked.Second;
    link.EndpointA.Target = linked.ApertureA;
    link.EndpointB.Target = endpointB.value_or(linked.ApertureB);
    worldScene.GetScene().GetRegistry().Components.AddComponent(linked.LinkEntity, link);
    worldScene.MarkDirty();
    return linked;
}
} // namespace

TEST_F(WorldCookTest, CooksASpatialLinkWithBothApertureFrames)
{
    WorldDocument world(Logging);
    const LinkedWorld linked = AuthorLinkedWorld(world);
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(cooked.Success) << cooked.Error;
    const WorldPartitionManifest manifest = ReadCookedWorld(cooked.CookedManifestPath);
    ASSERT_EQ(manifest.Zones.size(), 2u);
    ASSERT_EQ(manifest.Zones[0].Links.size(), 1u);
    ASSERT_EQ(manifest.Zones[1].Links.size(), 1u);
    const LinkEndpoint& a = manifest.Zones[0].Links[0];
    const LinkEndpoint& b = manifest.Zones[1].Links[0];
    ASSERT_TRUE(a.Aperture.has_value());
    ASSERT_TRUE(b.Aperture.has_value());
    EXPECT_EQ(a.Side, DockSide::A);
    EXPECT_NEAR(a.Aperture->Origin.Y, 2.0f, 1.0e-4f);
    EXPECT_NEAR(a.Aperture->Normal.Z, -1.0f, 1.0e-4f) << "the front is the entity's forward";
    EXPECT_NEAR(b.Aperture->Origin.X, 32.0f, 1.0e-4f);
    EXPECT_NEAR(b.Aperture->Normal.X, -1.0f, 1.0e-4f);
    EXPECT_EQ(a.Aperture->HalfExtents, LinkAperture{}.HalfExtents);

    // The scene holds each endpoint as the aperture's persistent id and nothing live.
    const fs::path scenePath = world.ResolveScenePath(world.Manifest().WorldSceneRef);
    const std::string scene = ReadFile(scenePath);
    EXPECT_NE(scene.find(PersistentEntityIdToString(linked.ApertureA)), std::string::npos);
    EXPECT_NE(scene.find(PersistentEntityIdToString(linked.ApertureB)), std::string::npos);
}

TEST_F(WorldCookTest, RefusesALinkNamingNoAperture)
{
    WorldDocument world(Logging);
    (void)AuthorLinkedWorld(world, PersistentEntityId{ 0x1234 });
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);
    EXPECT_FALSE(cooked.Success);
    EXPECT_NE(cooked.Error.find("partition.link.endpoint_not_aperture"), std::string::npos) << cooked.Error;
}

TEST_F(WorldCookTest, ALinkEditRestalesNoZone)
{
    WorldDocument world(Logging);
    const LinkedWorld linked = AuthorLinkedWorld(world);
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));
    const WorldCookResult first = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(first.Success) << first.Error;
    const WorldPartitionManifest before = ReadCookedWorld(first.CookedManifestPath);

    Registry& worldRegistry = world.WorldSceneDocument().GetScene().GetRegistry();
    worldRegistry.Components.TryGet<WorldLink>(linked.LinkEntity)->Directions = DockDirectionAToB;
    world.WorldSceneDocument().MarkDirty();
    ASSERT_TRUE(world.SaveWorld());
    const WorldCookResult second = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(second.Success) << second.Error;
    const WorldPartitionManifest after = ReadCookedWorld(second.CookedManifestPath);

    ASSERT_EQ(after.Zones.size(), before.Zones.size());
    for (std::size_t zone = 0; zone < after.Zones.size(); ++zone)
        EXPECT_EQ(after.Zones[zone].CookedContentHash, before.Zones[zone].CookedContentHash)
            << "a link's frames live in the manifest, not in a zone's cooked content";
    EXPECT_EQ(after.Zones[0].Links[0].Directions, DockDirectionAToB);
}

TEST_F(WorldCookTest, OnlyAnEditToALinkWithinAZoneRestalesThatZonesNavigation)
{
    WriteTestNavigationSettings(Root);

    WorldDocument world(Logging);
    const LinkedWorld linked = AuthorLinkedWorld(world);
    ASSERT_TRUE(world.SetFocusZone(linked.First));
    const PersistentEntityId c =
        PlaceAperture(world.FocusDocument(), Transform3f{ Vec3d{ -5, 2, 4 }, Quatf::Identity(), Vec3d::One() });
    const PersistentEntityId d = PlaceAperture(
        world.FocusDocument(),
        Transform3f{ Vec3d{ 5, 2, 4 }, Quatf::FromAxisAngle(Vec3d::Up(), 3.14159265f), Vec3d::One() });
    EditorDocument& worldScene = world.WorldSceneDocument();
    const EntityId withinEntity = worldScene.GetScene().CreateEntity(Vec3d{});
    WorldLink within;
    within.Id = world.MintLinkId();
    within.ZoneA = linked.First;
    within.ZoneB = linked.First;
    within.EndpointA.Target = c;
    within.EndpointB.Target = d;
    worldScene.GetScene().GetRegistry().Components.AddComponent(withinEntity, within);
    worldScene.MarkDirty();
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    const auto cook = [&] {
        const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);
        EXPECT_TRUE(cooked.Success) << cooked.Error;
        return ReadCookedWorld(cooked.CookedManifestPath);
    };
    const auto directions = [&](EntityId entity, std::uint32_t value) {
        world.WorldSceneDocument().GetScene().GetRegistry().Components.TryGet<WorldLink>(entity)->Directions = value;
        world.WorldSceneDocument().MarkDirty();
        ASSERT_TRUE(world.SaveWorld());
    };
    const WorldPartitionManifest before = cook();

    directions(linked.LinkEntity, DockDirectionAToB);
    const WorldPartitionManifest across = cook();
    ASSERT_EQ(across.Zones.size(), 2u);
    for (std::size_t zone = 0; zone < 2; ++zone)
        EXPECT_EQ(across.Zones[zone].CookedContentHash, before.Zones[zone].CookedContentHash)
            << "a link between zones gives neither zone's navigation anything";

    directions(withinEntity, DockDirectionAToB);
    const WorldPartitionManifest inside = cook();
    const ZoneHeader* first = FindZoneHeader(inside, linked.First);
    const ZoneHeader* second = FindZoneHeader(inside, linked.Second);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    EXPECT_NE(first->CookedContentHash, FindZoneHeader(across, linked.First)->CookedContentHash)
        << "the link within the first zone lost a direction its navigation walked";
    EXPECT_EQ(second->CookedContentHash, FindZoneHeader(across, linked.Second)->CookedContentHash);
}

// Live validation sees only open zones. A well-formed link inside a zone that
// is closed compiles without frames, and that alone is no error.
TEST_F(WorldCookTest, ASameZoneLinkInAClosedZoneIsNoLiveError)
{
    ZoneId second{};
    {
        WorldDocument world(Logging);
        world.NewWorld("TestWorld");
        const ZoneId first = world.Manifest().Zones[0].Id;
        second = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
        ASSERT_TRUE(world.SetZoneBounds(first, Aabb3d::FromMinMax(Vec3d{ -8, 0, -8 }, Vec3d{ 8, 4, 8 })));
        ASSERT_TRUE(world.SetZoneBounds(second, Aabb3d::FromMinMax(Vec3d{ 24, 0, -5 }, Vec3d{ 40, 4, 5 })));
        ASSERT_TRUE(world.SetFocusZone(second));
        const PersistentEntityId a =
            PlaceAperture(world.FocusDocument(), Transform3f{ Vec3d{ 28, 2, 0 }, Quatf::Identity(), Vec3d::One() });
        const PersistentEntityId b = PlaceAperture(
            world.FocusDocument(),
            Transform3f{ Vec3d{ 36, 2, 0 }, Quatf::FromAxisAngle(Vec3d::Up(), 3.14159265f), Vec3d::One() });
        WorldLink link;
        link.Id = world.MintLinkId();
        link.ZoneA = second;
        link.ZoneB = second;
        link.EndpointA.Target = a;
        link.EndpointB.Target = b;
        EditorDocument& worldScene = world.WorldSceneDocument();
        worldScene.GetScene().GetRegistry().Components.AddComponent(worldScene.GetScene().CreateEntity(Vec3d{}), link);
        worldScene.MarkDirty();
        ASSERT_TRUE(world.SetFocusZone(first));
        ASSERT_TRUE(world.SaveWorldAs(WorldPath()));
    }

    WorldDocument reloaded(Logging);
    ASSERT_TRUE(reloaded.LoadWorld(WorldPath()));
    if (reloaded.IsZoneOpen(second))
    {
        ASSERT_TRUE(reloaded.UnloadZone(second));
    }
    ASSERT_FALSE(reloaded.IsZoneOpen(second));
    reloaded.Revalidate();
    for (const ContentRiskRecord& record : reloaded.ValidationRecords())
        EXPECT_NE(record.Severity, ContentRiskSeverity::Error) << record.RuleId << ": " << record.Message;

    const WorldCookResult cooked = CookWorld(reloaded, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(cooked.Success) << cooked.Error;
    const WorldPartitionManifest manifest = ReadCookedWorld(cooked.CookedManifestPath);
    ASSERT_EQ(manifest.Zones[1].Links.size(), 2u);
    EXPECT_TRUE(manifest.Zones[1].Links[0].Aperture.has_value()) << "the cook opens every zone";
}

namespace
{
// A source room with a Direct light 2 m in front of its aperture, and a
// destination room 32 m along +X whose aperture faces +Z. The mapping is a
// translation, so the light's image sits 2 m behind the destination aperture
// and lights the destination floor in front of it, through the rectangle.
struct LitLinkedWorld
{
    ZoneId Source{};
    ZoneId Destination{};
    EntityId LinkEntity{};
    PersistentEntityId SourceAperture{};
    PersistentEntityId DestinationAperture{};
};

void AddPointLight(EditorDocument& document, const Vec3d& position, LightBakeContribution contribution)
{
    const EntityId entity = document.GetScene().CreateEntity(position);
    PointLightComponent light{};
    light.Intensity = 40.0f;
    light.Range = 12.0f;
    light.BakeContribution = contribution;
    document.GetScene().GetRegistry().Components.AddComponent(entity, light);
    document.MarkDirty();
}

void AddProbeVolume(EditorDocument& document, const Vec3d& position)
{
    const EntityId entity = document.GetScene().CreateEntity(position);
    IrradianceVolumeComponent volume{};
    volume.HalfExtents = Vec3d(1.0f, 1.0f, 1.0f);
    volume.CellSize = 1.0f;
    document.GetScene().GetRegistry().Components.AddComponent(entity, volume);
    document.MarkDirty();
}

LitLinkedWorld AuthorLitLinkedWorld(WorldDocument& world, std::uint32_t directions, bool destinationProbes,
                                    const Vec3d& destinationFloor = Vec3d{ 32, 0, 0 })
{
    LitLinkedWorld lit;
    world.NewWorld("TestWorld");
    lit.Source = world.Manifest().Zones[0].Id;
    lit.Destination = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
    EXPECT_TRUE(world.SetZoneBounds(lit.Source, Aabb3d::FromMinMax(Vec3d{ -8, 0, -8 }, Vec3d{ 8, 4, 8 })));
    EXPECT_TRUE(world.SetZoneBounds(lit.Destination, Aabb3d::FromMinMax(Vec3d{ 24, 0, -5 }, Vec3d{ 40, 4, 5 })));

    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 }, Vec3d{ 4.0, 0.25, 4.0 });
    AddPointLight(world.FocusDocument(), Vec3d{ 0, 2, -2 }, LightBakeContribution::Direct);
    lit.SourceAperture =
        PlaceAperture(world.FocusDocument(), Transform3f{ Vec3d{ 0, 2, 0 }, Quatf::Identity(), Vec3d::One() });

    EXPECT_TRUE(world.SetFocusZone(lit.Destination));
    world.FocusDocument().GetScene().CreateBrush(destinationFloor, Vec3d{ 4.0, 0.25, 4.0 });
    lit.DestinationAperture = PlaceAperture(
        world.FocusDocument(),
        Transform3f{ Vec3d{ 32, 2, 0 }, Quatf::FromAxisAngle(Vec3d::Up(), 3.14159265f), Vec3d::One() });
    if (destinationProbes)
        AddProbeVolume(world.FocusDocument(), Vec3d{ 32, 2, 2.5 });

    EditorDocument& worldScene = world.WorldSceneDocument();
    lit.LinkEntity = worldScene.GetScene().CreateEntity(Vec3d{});
    WorldLink link;
    link.Id = world.MintLinkId();
    link.ZoneA = lit.Source;
    link.ZoneB = lit.Destination;
    link.EndpointA.Target = lit.SourceAperture;
    link.EndpointB.Target = lit.DestinationAperture;
    link.Directions = directions;
    worldScene.GetScene().GetRegistry().Components.AddComponent(lit.LinkEntity, link);
    worldScene.MarkDirty();
    return lit;
}

WorldLink& EditLink(WorldDocument& world, const LitLinkedWorld& lit)
{
    world.WorldSceneDocument().MarkDirty();
    return *world.WorldSceneDocument().GetScene().GetRegistry().Components.TryGet<WorldLink>(lit.LinkEntity);
}

void SetEndpoints(WorldDocument& world, const LitLinkedWorld& lit, bool spatial)
{
    WorldLink& link = EditLink(world, lit);
    link.EndpointA.Target = spatial ? lit.SourceAperture : PersistentEntityId{};
    link.EndpointB.Target = spatial ? lit.DestinationAperture : PersistentEntityId{};
}

std::filesystem::path BesideScene(const std::filesystem::path& cookedScenePath, std::string_view file)
{
    std::string path = cookedScenePath.generic_string();
    path.resize(path.size() - std::string_view(".smap").size());
    return std::filesystem::path(path) / file;
}

// Sum of the decoded red channel over the zone's lightmap atlas.
double LightmapRedSum(const std::filesystem::path& cookedScenePath)
{
    TextureData atlas;
    std::string error;
    EXPECT_TRUE(LoadStexFromBytes(ReadBytes(BesideScene(cookedScenePath, "lightmap.stex")), atlas, &error))
        << error;
    double sum = 0.0;
    for (std::size_t offset = 0; offset + 4 <= atlas.Blob.size(); offset += 4)
    {
        std::uint32_t packed = 0;
        std::memcpy(&packed, atlas.Blob.data() + offset, sizeof(packed));
        const float scale = std::exp2(static_cast<float>(static_cast<int>(packed >> 27) - 15 - 9));
        sum += static_cast<double>(packed & 0x1FFu) * scale;
    }
    return sum;
}

std::filesystem::path ZoneScene(const std::filesystem::path& root, const WorldPartitionManifest& manifest,
                                ZoneId zone)
{
    for (const ZoneHeader& header : manifest.Zones)
        if (header.Id == zone)
            return CookedSceneFile(root, header.CookedSceneRef);
    ADD_FAILURE() << "zone " << ZoneIdToString(zone) << " is not in the cooked manifest";
    return {};
}

std::uint64_t ZoneHash(const WorldPartitionManifest& manifest, ZoneId zone)
{
    for (const ZoneHeader& header : manifest.Zones)
        if (header.Id == zone)
            return header.CookedContentHash;
    ADD_FAILURE() << "zone " << ZoneIdToString(zone) << " is not in the cooked manifest";
    return 0;
}
} // namespace

TEST_F(WorldCookTest, ABakedRoomLightsItsNeighbourThroughTheLinkAndUnlinkingRestoresTheSealedResult)
{
    WorldDocument world(Logging);
    const LitLinkedWorld lit = AuthorLitLinkedWorld(world, DockDirectionBoth, false);
    SetEndpoints(world, lit, false);
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));
    const WorldCookResult sealedCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(sealedCook.Success) << sealedCook.Error;
    EXPECT_EQ(sealedCook.LinkedHaloCount, 0u);
    const WorldPartitionManifest sealed = ReadCookedWorld(sealedCook.CookedManifestPath);
    EXPECT_FALSE(fs::exists(BesideScene(ZoneScene(Root, sealed, lit.Destination), "lightmap.stex")))
        << "the destination has no light of its own";

    SetEndpoints(world, lit, true);
    ASSERT_TRUE(world.SaveWorld());
    const WorldCookResult linkedCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(linkedCook.Success) << linkedCook.Error;
    EXPECT_EQ(linkedCook.LinkedHaloCount, 2u) << "one halo per direction the link carries";
    const WorldPartitionManifest linked = ReadCookedWorld(linkedCook.CookedManifestPath);
    EXPECT_NE(ZoneHash(linked, lit.Destination), ZoneHash(sealed, lit.Destination));
    EXPECT_EQ(ZoneHash(linked, lit.Source), ZoneHash(sealed, lit.Source))
        << "no light comes back from the unlit destination, so the source bakes as before";
    EXPECT_GT(LightmapRedSum(ZoneScene(Root, linked, lit.Destination)), 0.0);

    SetEndpoints(world, lit, false);
    ASSERT_TRUE(world.SaveWorld());
    const WorldCookResult unlinkedCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(unlinkedCook.Success) << unlinkedCook.Error;
    const WorldPartitionManifest unlinked = ReadCookedWorld(unlinkedCook.CookedManifestPath);
    EXPECT_EQ(ZoneHash(unlinked, lit.Destination), ZoneHash(sealed, lit.Destination));

    // Deleting the link entity outright seals the wall the same way.
    SetEndpoints(world, lit, true);
    world.WorldSceneDocument().GetScene().DestroyEntity(lit.LinkEntity);
    world.WorldSceneDocument().MarkDirty();
    ASSERT_TRUE(world.SaveWorld());
    const WorldCookResult deletedCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(deletedCook.Success) << deletedCook.Error;
    EXPECT_EQ(deletedCook.LinkedHaloCount, 0u);
    const WorldPartitionManifest deleted = ReadCookedWorld(deletedCook.CookedManifestPath);
    EXPECT_EQ(ZoneHash(deleted, lit.Destination), ZoneHash(sealed, lit.Destination));
    EXPECT_FALSE(fs::exists(BesideScene(ZoneScene(Root, deleted, lit.Destination), "lightmap.stex")));
}

TEST_F(WorldCookTest, ALinkCarriesBakedLightOnlyInItsAuthoredDirection)
{
    WorldDocument world(Logging);
    const LitLinkedWorld lit = AuthorLitLinkedWorld(world, DockDirectionBToA, false);
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));
    const WorldCookResult backwards = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(backwards.Success) << backwards.Error;
    EXPECT_EQ(backwards.LinkedHaloCount, 1u);
    EXPECT_FALSE(fs::exists(BesideScene(
        ZoneScene(Root, ReadCookedWorld(backwards.CookedManifestPath), lit.Destination), "lightmap.stex")));

    EditLink(world, lit).Directions = DockDirectionAToB;
    ASSERT_TRUE(world.SaveWorld());
    const WorldCookResult forwards = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(forwards.Success) << forwards.Error;
    EXPECT_EQ(forwards.LinkedHaloCount, 1u);
    EXPECT_GT(LightmapRedSum(ZoneScene(Root, ReadCookedWorld(forwards.CookedManifestPath), lit.Destination)),
              0.0);
}

TEST_F(WorldCookTest, ProbesBehindALinkSeeTheLitRoomThroughIt)
{
    LightingCookParams params;
    params.Probe.SkyColor = Vec3d(0.0f, 0.0f, 0.0f);
    params.Probe.GroundColor = Vec3d(0.0f, 0.0f, 0.0f);

    WorldDocument world(Logging);
    const LitLinkedWorld lit = AuthorLitLinkedWorld(world, DockDirectionBoth, true);
    SetEndpoints(world, lit, false);
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));
    const WorldCookResult sealedCook = CookWorld(world, Root, 16.0, Logging, nullptr, params);
    ASSERT_TRUE(sealedCook.Success) << sealedCook.Error;
    const double sealed = ProbeC0Sum(ZoneScene(Root, ReadCookedWorld(sealedCook.CookedManifestPath),
                                               lit.Destination));

    SetEndpoints(world, lit, true);
    ASSERT_TRUE(world.SaveWorld());
    const WorldCookResult linkedCook = CookWorld(world, Root, 16.0, Logging, nullptr, params);
    ASSERT_TRUE(linkedCook.Success) << linkedCook.Error;
    const double linked = ProbeC0Sum(ZoneScene(Root, ReadCookedWorld(linkedCook.CookedManifestPath),
                                               lit.Destination));
    EXPECT_EQ(sealed, 0.0) << "a black sky and no light of its own";
    EXPECT_GT(linked, 0.0);
}

TEST_F(WorldCookTest, LinkedLightBakesIdenticalBytesOnRepeatAndInEitherZoneOrder)
{
    WorldDocument world(Logging);
    const LitLinkedWorld lit = AuthorLitLinkedWorld(world, DockDirectionBoth, true);
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));
    const DocumentCookOptions rebuild{ .ForceRebuild = true };

    const WorldCookResult first = CookWorld(world, Root, 16.0, Logging, nullptr, {}, rebuild);
    ASSERT_TRUE(first.Success) << first.Error;
    const WorldPartitionManifest firstManifest = ReadCookedWorld(first.CookedManifestPath);
    const fs::path destination = ZoneScene(Root, firstManifest, lit.Destination);
    const std::vector<std::byte> lightmap = ReadBytes(BesideScene(destination, "lightmap.stex"));
    const std::vector<std::byte> probes = ReadBytes(BesideScene(destination, "probes.sprobe"));
    ASSERT_FALSE(lightmap.empty());
    ASSERT_FALSE(probes.empty());

    const WorldCookResult repeat = CookWorld(world, Root, 16.0, Logging, nullptr, {}, rebuild);
    ASSERT_TRUE(repeat.Success) << repeat.Error;
    const WorldPartitionManifest repeatManifest = ReadCookedWorld(repeat.CookedManifestPath);
    EXPECT_EQ(ZoneHash(repeatManifest, lit.Destination), ZoneHash(firstManifest, lit.Destination));
    EXPECT_EQ(ReadBytes(BesideScene(ZoneScene(Root, repeatManifest, lit.Destination), "lightmap.stex")), lightmap);
    EXPECT_EQ(ReadBytes(BesideScene(ZoneScene(Root, repeatManifest, lit.Destination), "probes.sprobe")), probes);

    // The same world with its zones listed the other way round.
    std::optional<JsonValue> saved = JsonParse(ReadFile(WorldPath()));
    ASSERT_TRUE(saved.has_value());
    for (auto& [key, value] : saved->AsObject())
        if (key == "zones")
            std::reverse(value.AsArray().begin(), value.AsArray().end());
    std::ofstream(WorldPath(), std::ios::binary | std::ios::trunc) << JsonStringify(*saved, true);

    WorldDocument reversed(Logging);
    ASSERT_TRUE(reversed.LoadWorld(WorldPath()));
    ASSERT_EQ(reversed.Manifest().Zones.front().Id, lit.Destination);
    const WorldCookResult swapped = CookWorld(reversed, Root, 16.0, Logging, nullptr, {}, rebuild);
    ASSERT_TRUE(swapped.Success) << swapped.Error;
    const WorldPartitionManifest swappedManifest = ReadCookedWorld(swapped.CookedManifestPath);
    for (const ZoneId zone : { lit.Source, lit.Destination })
        EXPECT_EQ(ZoneHash(swappedManifest, zone), ZoneHash(firstManifest, zone));
    EXPECT_EQ(ReadBytes(BesideScene(ZoneScene(Root, swappedManifest, lit.Destination), "lightmap.stex")), lightmap);
    EXPECT_EQ(ReadBytes(BesideScene(ZoneScene(Root, swappedManifest, lit.Destination), "probes.sprobe")), probes);
}

TEST_F(WorldCookTest, MovingAnApertureRestalesTheZonesItLightsAndAnUnrelatedLinkRestalesNeither)
{
    WorldDocument world(Logging);
    const LitLinkedWorld lit = AuthorLitLinkedWorld(world, DockDirectionBoth, true);
    // A third lit zone far away, with a link of its own between two apertures.
    const ZoneId third = world.AddZone(world.Manifest().Graphs[0].Id, "Third");
    ASSERT_TRUE(world.SetZoneBounds(third, Aabb3d::FromMinMax(Vec3d{ 490, 0, -10 }, Vec3d{ 510, 4, 10 })));
    ASSERT_TRUE(world.SetFocusZone(third));
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 500, 0, 0 }, Vec3d{ 8.0, 0.25, 8.0 });
    AddPointLight(world.FocusDocument(), Vec3d{ 500, 2, -2 }, LightBakeContribution::Direct);
    AddProbeVolume(world.FocusDocument(), Vec3d{ 500, 2, 4 });
    const PersistentEntityId thirdA =
        PlaceAperture(world.FocusDocument(), Transform3f{ Vec3d{ 500, 2, 0 }, Quatf::Identity(), Vec3d::One() });
    const PersistentEntityId thirdB = PlaceAperture(
        world.FocusDocument(),
        Transform3f{ Vec3d{ 506, 2, 0 }, Quatf::FromAxisAngle(Vec3d::Up(), 3.14159265f), Vec3d::One() });
    EditorDocument& worldScene = world.WorldSceneDocument();
    const EntityId unrelatedEntity = worldScene.GetScene().CreateEntity(Vec3d{});
    WorldLink unrelated;
    unrelated.Id = world.MintLinkId();
    unrelated.ZoneA = third;
    unrelated.ZoneB = third;
    unrelated.EndpointA.Target = thirdA;
    unrelated.EndpointB.Target = thirdB;
    worldScene.GetScene().GetRegistry().Components.AddComponent(unrelatedEntity, unrelated);
    worldScene.MarkDirty();
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    const WorldCookResult firstCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(firstCook.Success) << firstCook.Error;
    const WorldPartitionManifest before = ReadCookedWorld(firstCook.CookedManifestPath);

    // The unrelated link now carries one way only: the zone it lights recooks,
    // the two it does not light keep their hashes.
    world.WorldSceneDocument().GetScene().GetRegistry().Components.TryGet<WorldLink>(unrelatedEntity)->Directions =
        DockDirectionAToB;
    world.WorldSceneDocument().MarkDirty();
    ASSERT_TRUE(world.SaveWorld());
    const WorldCookResult unrelatedCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(unrelatedCook.Success) << unrelatedCook.Error;
    const WorldPartitionManifest afterUnrelated = ReadCookedWorld(unrelatedCook.CookedManifestPath);
    EXPECT_EQ(ZoneHash(afterUnrelated, lit.Source), ZoneHash(before, lit.Source));
    EXPECT_EQ(ZoneHash(afterUnrelated, lit.Destination), ZoneHash(before, lit.Destination));
    EXPECT_NE(ZoneHash(afterUnrelated, third), ZoneHash(before, third));

    // Moving the source aperture changes its own zone and the zone it lights,
    // and nothing else.
    ASSERT_TRUE(world.SetFocusZone(lit.Source));
    EditorScene& sourceScene = world.FocusDocument().GetScene();
    for (const EntityId entity : sourceScene.GetRegistry().Components.GetAliveEntities())
        if (sourceScene.GetRegistry().Components.TryGet<LinkAperture>(entity) != nullptr)
            sourceScene.SetWorldTransform(entity,
                                          Transform3f{ Vec3d{ 0.25, 2, 0 }, Quatf::Identity(), Vec3d::One() });
    sourceScene.RefreshDerivedTransforms();
    world.FocusDocument().MarkDirty();
    ASSERT_TRUE(world.SaveWorld());
    const WorldCookResult movedCook = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(movedCook.Success) << movedCook.Error;
    const WorldPartitionManifest afterMove = ReadCookedWorld(movedCook.CookedManifestPath);
    EXPECT_NE(ZoneHash(afterMove, lit.Source), ZoneHash(afterUnrelated, lit.Source));
    EXPECT_NE(ZoneHash(afterMove, lit.Destination), ZoneHash(afterUnrelated, lit.Destination));
    EXPECT_EQ(ZoneHash(afterMove, third), ZoneHash(afterUnrelated, third));
}

namespace
{
void AddBrush(WorldDocument& world, ZoneId zone, const Vec3d& centre, const Vec3d& halfExtents)
{
    ASSERT_TRUE(world.SetFocusZone(zone));
    world.FocusDocument().GetScene().CreateBrush(centre, halfExtents);
    world.FocusDocument().MarkDirty();
}

std::uint64_t CookedZoneHash(WorldDocument& world, const fs::path& root, LoggingProvider& logging, ZoneId zone,
                             const LightingCookParams& params, WorldPartitionManifest* manifest = nullptr)
{
    EXPECT_TRUE(world.SaveWorld());
    const WorldCookResult cooked = CookWorld(world, root, 16.0, logging, nullptr, params);
    EXPECT_TRUE(cooked.Success) << cooked.Error;
    const WorldPartitionManifest published = ReadCookedWorld(cooked.CookedManifestPath);
    if (manifest != nullptr)
        *manifest = published;
    return ZoneHash(published, zone);
}
} // namespace

TEST_F(WorldCookTest, OnlySourceEditsOnALinkedLightPathRestaleALightmapOnlyDestination)
{
    // A short probe reach keeps the ordinary neighbour halo out of the way:
    // the two zones are 32 m apart.
    LightingCookParams params;
    params.Probe.MaxRayDistance = 5.0f;
    WorldDocument world(Logging);
    const LitLinkedWorld lit = AuthorLitLinkedWorld(world, DockDirectionAToB, false);
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));
    const std::uint64_t before = CookedZoneHash(world, Root, Logging, lit.Destination, params);

    // Off every path from the source rectangle to its light, and an Indirect
    // light, which a destination without probes never reads.
    AddBrush(world, lit.Source, Vec3d{ 6, 2, -6 }, Vec3d{ 0.25, 0.25, 0.25 });
    AddPointLight(world.FocusDocument(), Vec3d{ 5, 2, -5 }, LightBakeContribution::Indirect);
    const std::uint64_t offPath = CookedZoneHash(world, Root, Logging, lit.Destination, params);
    EXPECT_EQ(offPath, before);

    // Between the source aperture and its light.
    AddBrush(world, lit.Source, Vec3d{ 0.5, 2.5, -1 }, Vec3d{ 0.1, 0.1, 0.1 });
    const std::uint64_t onPath = CookedZoneHash(world, Root, Logging, lit.Destination, params);
    EXPECT_NE(onPath, before);
}

TEST_F(WorldCookTest, AFurtherApertureStopsProbeRaysAndAFarOneChangesNothing)
{
    LightingCookParams params;
    params.Probe.SkyColor = Vec3d(0.0f, 0.0f, 0.0f);
    params.Probe.GroundColor = Vec3d(0.0f, 0.0f, 0.0f);

    // The lit world's source room gains a wall behind its light for probe rays
    // to bounce off, and a second aperture, linked from a third zone, standing
    // between the source aperture and that wall.
    WorldDocument world(Logging);
    const LitLinkedWorld lit = AuthorLitLinkedWorld(world, DockDirectionAToB, true);
    ASSERT_TRUE(world.SetZoneBounds(lit.Source, Aabb3d::FromMinMax(Vec3d{ -8, 0, -210 }, Vec3d{ 8, 4, 8 })));
    AddBrush(world, lit.Source, Vec3d{ 0, 2, -4.5 }, Vec3d{ 4, 2, 0.5 });
    const Quatf facingPlusZ = Quatf::FromAxisAngle(Vec3d::Up(), 3.14159265f);
    const PersistentEntityId inner =
        PlaceAperture(world.FocusDocument(), Transform3f{ Vec3d{ 0, 2, -2.5 }, facingPlusZ, Vec3d::One() });
    const ZoneId third = world.AddZone(world.Manifest().Graphs[0].Id, "Third");
    ASSERT_TRUE(world.SetZoneBounds(third, Aabb3d::FromMinMax(Vec3d{ 56, 0, -8 }, Vec3d{ 72, 4, 8 })));
    ASSERT_TRUE(world.SetFocusZone(third));
    const PersistentEntityId thirdAperture =
        PlaceAperture(world.FocusDocument(), Transform3f{ Vec3d{ 64, 2, 0 }, Quatf::Identity(), Vec3d::One() });

    EditorDocument& worldScene = world.WorldSceneDocument();
    const EntityId innerLinkEntity = worldScene.GetScene().CreateEntity(Vec3d{});
    WorldLink innerLink;
    innerLink.Id = world.MintLinkId();
    innerLink.ZoneA = third;
    innerLink.ZoneB = lit.Source;
    innerLink.Directions = DockDirectionAToB;
    worldScene.GetScene().GetRegistry().Components.AddComponent(innerLinkEntity, innerLink);
    worldScene.MarkDirty();
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    const auto innerLinkSpatial = [&](bool spatial)
    {
        WorldLink& link = *world.WorldSceneDocument().GetScene().GetRegistry().Components.TryGet<WorldLink>(
            innerLinkEntity);
        link.EndpointA.Target = spatial ? thirdAperture : PersistentEntityId{};
        link.EndpointB.Target = spatial ? inner : PersistentEntityId{};
        world.WorldSceneDocument().MarkDirty();
    };

    WorldPartitionManifest manifest;
    const std::uint64_t openHash = CookedZoneHash(world, Root, Logging, lit.Destination, params, &manifest);
    const double open = ProbeC0Sum(ZoneScene(Root, manifest, lit.Destination));
    ASSERT_GT(open, 0.0);

    innerLinkSpatial(true);
    const std::uint64_t stoppedHash = CookedZoneHash(world, Root, Logging, lit.Destination, params, &manifest);
    EXPECT_NE(stoppedHash, openHash);
    EXPECT_LT(ProbeC0Sum(ZoneScene(Root, manifest, lit.Destination)), open);

    // The same aperture far down the source zone, beyond any continued ray.
    ASSERT_TRUE(world.SetFocusZone(lit.Source));
    EditorScene& sourceScene = world.FocusDocument().GetScene();
    for (const EntityId entity : sourceScene.GetRegistry().Components.GetAliveEntities())
        if (sourceScene.GetRegistry().Components.TryGet<LinkAperture>(entity) != nullptr
            && sourceScene.PersistentIdOf(entity) == inner)
            sourceScene.SetWorldTransform(entity, Transform3f{ Vec3d{ 0, 2, -200 }, facingPlusZ, Vec3d::One() });
    sourceScene.RefreshDerivedTransforms();
    world.FocusDocument().MarkDirty();
    EXPECT_EQ(CookedZoneHash(world, Root, Logging, lit.Destination, params), openHash);
}

TEST_F(WorldCookTest, ALinkOutOfReachOfAZonesSurfacesAndProbesNeitherFeedsNorRestalesIt)
{
    WorldDocument world(Logging);
    const LitLinkedWorld lit = AuthorLitLinkedWorld(world, DockDirectionAToB, true);
    ASSERT_TRUE(world.SetZoneBounds(lit.Destination, Aabb3d::FromMinMax(Vec3d{ 24, 0, -210 }, Vec3d{ 40, 4, 5 })));
    // A third lit zone, and an aperture far down the destination zone that
    // its link would light.
    const ZoneId third = world.AddZone(world.Manifest().Graphs[0].Id, "Third");
    ASSERT_TRUE(world.SetZoneBounds(third, Aabb3d::FromMinMax(Vec3d{ 56, 0, -8 }, Vec3d{ 72, 4, 8 })));
    AddBrush(world, third, Vec3d{ 64, 0, 0 }, Vec3d{ 4, 0.25, 4 });
    AddPointLight(world.FocusDocument(), Vec3d{ 64, 2, -2 }, LightBakeContribution::Direct);
    const PersistentEntityId thirdAperture =
        PlaceAperture(world.FocusDocument(), Transform3f{ Vec3d{ 64, 2, 0 }, Quatf::Identity(), Vec3d::One() });
    ASSERT_TRUE(world.SetFocusZone(lit.Destination));
    const PersistentEntityId far = PlaceAperture(
        world.FocusDocument(),
        Transform3f{ Vec3d{ 32, 2, -180 }, Quatf::FromAxisAngle(Vec3d::Up(), 3.14159265f), Vec3d::One() });

    EditorDocument& worldScene = world.WorldSceneDocument();
    const EntityId farLinkEntity = worldScene.GetScene().CreateEntity(Vec3d{});
    WorldLink farLink;
    farLink.Id = world.MintLinkId();
    farLink.ZoneA = third;
    farLink.ZoneB = lit.Destination;
    farLink.Directions = DockDirectionAToB;
    worldScene.GetScene().GetRegistry().Components.AddComponent(farLinkEntity, farLink);
    worldScene.MarkDirty();
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));
    const std::uint64_t before = CookedZoneHash(world, Root, Logging, lit.Destination, {});

    WorldLink& link =
        *world.WorldSceneDocument().GetScene().GetRegistry().Components.TryGet<WorldLink>(farLinkEntity);
    link.EndpointA.Target = thirdAperture;
    link.EndpointB.Target = far;
    world.WorldSceneDocument().MarkDirty();
    EXPECT_EQ(CookedZoneHash(world, Root, Logging, lit.Destination, {}), before);
}

TEST_F(WorldCookTest, LinkedLightReachesAChartedMeshThatCastsNothing)
{
    // A one-metre panel with a lightmap sheet, facing -Z.
    MeshGeometry panel;
    for (const auto& [x, y] : { std::pair{ -0.5f, -0.5f }, std::pair{ 0.5f, -0.5f }, std::pair{ 0.5f, 0.5f },
                                std::pair{ -0.5f, 0.5f } })
    {
        StaticMeshVertex vertex;
        vertex.Position = Vec3d(x, y, 0.0f);
        vertex.Normal = Vec3d(0.0f, 0.0f, -1.0f);
        vertex.Tangent = Vec4(1.0f, 0.0f, 0.0f, 1.0f);
        vertex.LightmapU = static_cast<std::uint16_t>((x + 0.5f) * 65535.0f);
        vertex.LightmapV = static_cast<std::uint16_t>((y + 0.5f) * 65535.0f);
        panel.Vertices.push_back(vertex);
    }
    panel.Indices = { 0, 2, 1, 0, 3, 2 };
    panel.LocalBounds = Aabb3d::FromMinMax(Vec3d(-0.5f, -0.5f, 0.0f), Vec3d(0.5f, 0.5f, 0.0f));
    panel.Sections.push_back(StaticMeshSection{ .IndexOffset = 0, .IndexCount = 6, .VertexOffset = 0, .VertexCount = 4 });
    fs::create_directories(Root / "meshes");
    MeshSerializer meshes(Logging);
    ASSERT_TRUE(meshes.WriteToFile((Root / "meshes/panel.smesh").generic_string(), panel));
    std::ofstream(Root / "meshes/panel.smesh.meta", std::ios::trunc) << "{ \"id\": \"5a1e7c0ffee00001\" }";
    RuntimeAssets assets(Logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{});
    (void)ScanAssetsDirectory(Root.generic_string(), assets.Registry, assets.Assets.Kinds());
    ASSERT_TRUE(assets.Assets.LoadLease("asset://meshes/panel.smesh", AssetType::StaticMesh).IsValid());

    // Every brush in the destination is out of the carried light's range; the
    // only surface near the aperture is the panel, which casts nothing.
    WorldDocument world(Logging);
    const LitLinkedWorld lit = AuthorLitLinkedWorld(world, DockDirectionAToB, false, Vec3d{ 32, 0, -60 });
    ASSERT_TRUE(world.SetZoneBounds(lit.Destination, Aabb3d::FromMinMax(Vec3d{ 24, 0, -70 }, Vec3d{ 40, 4, 5 })));
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));
    const fs::path destinationScene = world.ResolveScenePath(world.Manifest().Zones[1].SceneRef);
    EditSavedScene(destinationScene, [](Json5Value& root)
    {
        std::optional<Json5Value> panelEntity = Json5Parse(R"({
            id: "5a1e7c0ffee00002",
            components: {
                Transform: { local: { position: [32, 2, 1.5], rotation: [0, 0, 0, 1], scale: [1, 1, 1] } },
                StaticMesh: { mesh: "asset://meshes/panel.smesh", materials: [], affects_baked_lighting: false },
            },
        })");
        ASSERT_TRUE(panelEntity.has_value());
        root.FindMutable("entities")->Elements.push_back(std::move(*panelEntity));
    });

    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, &assets);
    ASSERT_TRUE(cooked.Success) << cooked.Error;
    const fs::path scene = ZoneScene(Root, ReadCookedWorld(cooked.CookedManifestPath), lit.Destination);
    ASSERT_TRUE(fs::exists(BesideScene(scene, "lightmap.stex")));
    EXPECT_GT(LightmapRedSum(scene), 0.0);
}

// Navigation is per zone, so a world scene's would be read by nothing.
TEST_F(WorldCookTest, AWorldSceneNamesItsProbesAndNothingOnlyAZoneUses)
{
    WriteTestNavigationSettings(Root);
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    EditorScene& scene = world.WorldSceneDocument().GetScene();
    scene.CreateBrush(Vec3d{ 64, -0.5f, 0 }, Vec3d{ 5, 0.5f, 5 });
    IrradianceVolumeComponent volume;
    volume.HalfExtents = Vec3d(1.0f, 1.0f, 1.0f);
    scene.GetRegistry().Components.AddComponent(scene.CreateEntity(Vec3d{ 64, 2, 0 }), volume);
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));

    // As a cook that did bake it would have left it.
    DocumentCookOptions options;
    options.OutputNamespace = "_world-generations/test/world_scene";
    const DocumentCookResult before =
        CookDocument(world.ResolveScenePath(world.Manifest().WorldSceneRef), Root, 16.0, nullptr, nullptr, {}, options);
    ASSERT_TRUE(before.Success) << before.Error;
    ASSERT_TRUE(ReadCookedScene(before.CookedScenePath).Sidecars.Navigation.has_value());
    ASSERT_TRUE(ReadCookedScene(before.CookedScenePath).Sidecars.Acoustics.has_value());

    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(cooked.Success) << cooked.Error;
    const WorldPartitionManifest manifest = ReadCookedWorld(cooked.CookedManifestPath);
    const SmapSidecars sidecars = ReadCookedScene(CookedSceneFile(Root, manifest.CookedWorldSceneRef)).Sidecars;
    EXPECT_FALSE(sidecars.Navigation.has_value());
    EXPECT_FALSE(sidecars.Acoustics.has_value());
    ASSERT_TRUE(sidecars.Probes.has_value());
    EXPECT_TRUE(fs::exists(CookedSceneFile(Root, *sidecars.Probes)));
    EXPECT_TRUE(ReadCookedScene(CookedSceneFile(Root, manifest.Zones[0].CookedSceneRef)).Sidecars.Navigation.has_value());
}

TEST_F(WorldCookTest, ANavigationLinkInAWorldSceneIsWarnedAbout)
{
    CapturedLog& log = Logging.AddSink<CapturedLog>();
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");
    EditorScene& scene = world.WorldSceneDocument().GetScene();
    ASSERT_TRUE(world.SaveWorldAs(WorldPath()));
    ASSERT_TRUE(CookWorld(world, Root, 16.0, Logging, nullptr).Success);
    EXPECT_EQ(log.Count("navigation links"), 0u);

    NavLink link;
    link.Id = NavLinkId{ 0xabcdef };
    link.Traversal = NavTraversalName("navigation.traversal.jump");
    link.ExitOffset = Vec3d{ 4, 0, 0 };
    scene.GetRegistry().Components.AddComponent(scene.CreateEntity(Vec3d{}), link);
    world.WorldSceneDocument().MarkDirty();
    ASSERT_TRUE(world.SaveWorld());
    ASSERT_TRUE(CookWorld(world, Root, 16.0, Logging, nullptr).Success);
    EXPECT_EQ(log.Count(LogLevel::Warning, "navigation links"), 1u);
}
