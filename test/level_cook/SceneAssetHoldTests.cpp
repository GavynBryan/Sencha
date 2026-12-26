// What a scene names stays loaded with what was made from it, and no longer than the content it came from.

#include "ScriptedGame.h"

#include "../support/SidecarFiles.h"

#include <app/Engine.h>
#include <app/LoadedLevel.h>
#include <app/RuntimeContent.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetLease.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/AssetStoreTable.h>
#include <core/handle/ILifetimeOwner.h>
#include <world/RuntimeWorld.h>
#include <world/scene/SmapFormat.h>
#include <zone/CookedWorldFile.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/ZoneSceneAssets.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr ZoneId kHall{ 0xa1 };
constexpr GraphId kGraph{ 0xb1 };
constexpr const char* kNamed = "asset://prefabs/named.smap";

RuntimeAssets& AssetsOf(ScriptedGame& game)
{
    return game.GetEngine().Content().Assets();
}

AssetRef AddScene(ScriptedGame& game, const std::string& path, std::vector<SmapDependency> dependencies)
{
    SmapContents contents;
    contents.Dependencies = std::move(dependencies);
    std::vector<std::byte> bytes;
    SmapError error;
    EXPECT_TRUE(WriteSmap(contents, game.GetEngine().SceneSerializers(), bytes, &error)) << error.Message;
    AssetRef scene = RefByPath(AssetType::Scene, path);
    EXPECT_TRUE(AssetsOf(game).Registry.Register(InMemory(scene, std::move(bytes))));
    return scene;
}

// A world whose own scene holds no entity and names a prefab.
void AddWorldThatNamesAPrefab(ScriptedGame& game)
{
    const AssetRef named = AddScene(game, kNamed, {});
    WorldPartitionManifest world;
    world.Name = "Halls";
    world.Graphs.push_back({ .Id = kGraph, .Name = "Halls" });
    world.CookedWorldSceneRef = AddScene(game, "asset://levels/world.smap", { { .Id = named.Id, .Path = named.Path } });
    ZoneHeader hall;
    hall.Id = kHall;
    hall.Graph = kGraph;
    hall.SceneRef = "levels/hall.sscene";
    hall.Bounds = Aabb3d::FromMinMax(Vec3d(0, 0, 0), Vec3d(10, 4, 10));
    hall.CookedSceneRef = AddScene(game, "asset://levels/hall.smap", {});
    world.Zones.push_back(hall);
    world.StartZone = kHall;
    EXPECT_TRUE(AssetsOf(game).Registry.Register(
        InMemory(RefByPath(AssetType::World, "asset://worlds/halls.swmap"), EncodeCookedWorld(world))));
}

// Runs `work` before the first frame, since a frame may not see a zone come or go.
void RunBetweenFrames(ScriptedGame::Start work)
{
    (void)ScriptedGame::Run([](EngineRuntimeConfig& config) { config.ContentRoots = {}; },
                            [](ScriptedGame&) { return ScriptedGame::Step::Done; }, std::move(work));
}
} // namespace

TEST(SceneAssetHolds, WhatAWorldsSceneNamesStaysLoadedUntilTheLevelUnloads)
{
    RunBetweenFrames([](ScriptedGame& game) {
        AddWorldThatNamesAPrefab(game);
        const ConsoleResult loaded = game.Level().LoadWorld("halls", kHall);
        EXPECT_TRUE(loaded.Succeeded()) << (loaded.Output.empty() ? std::string() : loaded.Output[0].Text);
        EXPECT_TRUE(AssetsOf(game).Scenes.Find(kNamed).IsValid());
        game.Level().Unload();
        EXPECT_FALSE(AssetsOf(game).Scenes.Find(kNamed).IsValid());
    });
}

TEST(SceneAssetHolds, AZoneAGameLeavesLoadedLetsGoBeforeTheContentDoes)
{
    // Stands for a cache, which must still be published when it is given its reference back.
    struct Cache final : ILifetimeOwner
    {
        void Attach(std::uint64_t) override {}
        void Detach(std::uint64_t) override
        {
            const AssetStoreTable* stores = Entities->TryGetResource<AssetStoreTable>();
            WasPublished = stores != nullptr && stores->Find(AssetType::Scene, AssetArity::Single) != nullptr;
        }
        World* Entities = nullptr;
        std::optional<bool> WasPublished;
    };
    Cache cache;
    RunBetweenFrames([&](ScriptedGame& game) {
        RuntimeWorld& world = game.GetEngine().World();
        cache.Entities = &world.Entities();
        std::vector<AssetLease> held;
        held.push_back(AssetLease::Adopt(AssetType::Scene, cache, 1));
        world.AttachZone(kHall).Resources.Add<ZoneSceneAssets>(std::move(held));
    });
    EXPECT_EQ(cache.WasPublished, std::optional(true));
}
