#include "../support/CapturedLog.h"
#include "../support/MemoryContent.h"

#include <assets/package/PackageLayout.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/logging/LoggingProvider.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <zone/CookedWorldFile.h>
#include <zone/WorldPartitionManifest.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    using Paths = std::vector<std::string>;

    constexpr std::uint32_t kFromAToB = 1;
    constexpr std::uint32_t kFromBToA = 2;

    std::vector<std::byte> SceneNaming(const Paths& assets, SmapSidecars sidecars = {})
    {
        SmapContents scene;
        scene.Sidecars = std::move(sidecars);
        for (const std::string& path : assets)
            scene.Dependencies.push_back({ .Id = {}, .Path = path });
        std::vector<std::byte> bytes;
        EXPECT_TRUE(WriteSmap(scene, ComponentSerializerRegistry{}, bytes));
        return bytes;
    }

    // Clear of the ids the engine keeps for itself.
    ZoneId Numbered(std::uint64_t zone) { return ZoneId{ 100 + zone }; }

    // Zones by number, each with a scene of its own name: zone 3's is asset://3.smap.
    class HandMadeWorld
    {
    public:
        explicit HandMadeWorld(std::initializer_list<std::uint64_t> zones)
        {
            for (const std::uint64_t zone : zones)
                World.Zones.push_back({ .Id = Numbered(zone),
                                        .Bounds = Aabb3d::FromMinMax(Vec3d{ 0, 0, 0 }, Vec3d{ 1, 1, 1 }),
                                        .CookedSceneRef = { AssetType::Scene, std::format("asset://{}.smap", zone) } });
        }

        void Door(std::uint64_t a, std::uint64_t b, std::uint32_t directions = kFromAToB | kFromBToA)
        {
            const DockId id{ ++Doors };
            Zone(a).Docks.push_back({ .Id = id, .OwnerZone = Numbered(a), .OtherZone = Numbered(b),
                                      .Side = DockSide::A, .Directions = directions });
            Zone(b).Docks.push_back({ .Id = id, .OwnerZone = Numbered(b), .OtherZone = Numbered(a),
                                      .Side = DockSide::B, .Directions = directions });
        }

        void Link(std::uint64_t a, std::uint64_t b)
        {
            Zone(a).Links.push_back({ .Id = LinkId{ ++Doors }, .OwnerZone = Numbered(a), .OtherZone = Numbered(b),
                                      .Side = DockSide::A });
        }

        WorldPartitionManifest World;

    private:
        ZoneHeader& Zone(std::uint64_t id) { return *std::ranges::find(World.Zones, Numbered(id), &ZoneHeader::Id); }

        std::uint64_t Doors = 0;
    };

    class HandMadeRoot
    {
    public:
        HandMadeRoot()
            : Log(Logging.AddSink<CapturedLog>())
            , Mounted(Logging, Serializers)
        {
        }

        void Add(std::string path, AssetType type, std::vector<std::byte> bytes)
        {
            const std::shared_ptr<const IAssetContent> content = MemoryContent(std::move(bytes));
            EXPECT_TRUE(Mounted.Registry.Register(
                { .Type = type, .SourceKind = AssetSourceKind::File, .Path = path, .Content = content })) << path;
            Assets.push_back({ .Entry = { .Path = std::move(path), .Type = type }, .Content = content });
        }
        void Add(std::string path, AssetType type, std::string_view text = "x")
        {
            const std::span<const std::byte> bytes = std::as_bytes(std::span(text));
            Add(std::move(path), type, std::vector(bytes.begin(), bytes.end()));
        }
        void AddScene(std::string path, const Paths& names = {}) { Add(std::move(path), AssetType::Scene, SceneNaming(names)); }
        void AddWorld(std::string path, const HandMadeWorld& world)
        {
            Add(std::move(path), AssetType::World, EncodeCookedWorld(world.World));
        }

        // The runs, by path.
        [[nodiscard]] std::vector<Paths> Runs() const
        {
            std::vector<Paths> runs;
            for (const PackagedRun& run : LayOutPackage(Assets, Mounted))
                std::ranges::transform(run, std::back_inserter(runs.emplace_back()),
                                       [](const ContentRootAsset& asset) { return asset.Entry.Path; });
            return runs;
        }

        LoggingProvider Logging;
        CapturedLog& Log;
        ComponentSerializerRegistry Serializers;
        RuntimeAssets Mounted;
        std::vector<ContentRootAsset> Assets;
    };
}

TEST(PackageLayout, ZonesFollowInTheOrderAPlayerCanReachThem)
{
    HandMadeWorld world{ 1, 2, 3, 4, 5 };
    world.World.StartZone = Numbered(3);
    world.World.CookedWorldSceneRef = { AssetType::Scene, "asset://sky.smap" };
    world.Door(3, 5);
    world.Door(5, 1);
    world.Link(3, 4);
    HandMadeRoot root;
    for (const char* scene : { "1", "2", "3", "4", "5", "sky" })
        root.AddScene(std::format("asset://{}.smap", scene));
    root.AddWorld("asset://w.swmap", world);

    // Zone 2 is reached from nowhere, so it follows all that are.
    EXPECT_EQ(root.Runs(), (std::vector<Paths>{ { "asset://w.swmap" }, { "asset://sky.smap" }, { "asset://3.smap" },
                                                { "asset://5.smap" }, { "asset://4.smap" }, { "asset://1.smap" },
                                                { "asset://2.smap" } }));
    EXPECT_EQ(root.Log.Warnings(), Paths{});
}

TEST(PackageLayout, ADoorThatOnlyLetsPlayersOutIsNoWayIn)
{
    HandMadeWorld world{ 1, 2, 3 };
    world.World.StartZone = Numbered(1);
    world.Door(1, 2, kFromBToA);
    world.Door(1, 3, kFromAToB);
    HandMadeRoot root;
    for (const int zone : { 1, 2, 3 })
        root.AddScene(std::format("asset://{}.smap", zone));
    root.AddWorld("asset://w.swmap", world);
    EXPECT_EQ(root.Runs(), (std::vector<Paths>{ { "asset://w.swmap" }, { "asset://1.smap" }, { "asset://3.smap" },
                                                { "asset://2.smap" } }));
}

TEST(PackageLayout, AWorldWithNoStartZoneBeginsAtItsFirst)
{
    HandMadeWorld world{ 1, 2, 3 };
    world.Door(2, 1);
    HandMadeRoot root;
    for (const int zone : { 3, 2, 1 })
        root.AddScene(std::format("asset://{}.smap", zone));
    root.AddWorld("asset://w.swmap", world);
    EXPECT_EQ(root.Runs(), (std::vector<Paths>{ { "asset://w.swmap" }, { "asset://1.smap" }, { "asset://2.smap" },
                                                { "asset://3.smap" } }));
}

TEST(PackageLayout, WhatTwoZonesUseStandsWithTheFirstOfThem)
{
    HandMadeWorld world{ 1, 2 };
    world.World.StartZone = Numbered(2);
    world.Door(1, 2);
    HandMadeRoot root;
    root.Add("asset://brick.png", AssetType::Texture);
    root.Add("asset://brick.smat", AssetType::Material,
             R"({ "version": 2, "base_color_texture": "asset://brick.png" })");
    root.Add("asset://lamp.png", AssetType::Texture);
    root.AddScene("asset://1.smap", { "asset://brick.smat", "asset://lamp.png" });
    root.AddScene("asset://2.smap", { "asset://brick.smat" });
    root.AddWorld("asset://w.swmap", world);
    const std::vector<Paths> runs = root.Runs();
    EXPECT_EQ(runs, (std::vector<Paths>{ { "asset://w.swmap" },
                                         { "asset://2.smap", "asset://brick.smat", "asset://brick.png" },
                                         { "asset://1.smap", "asset://lamp.png" } }));
}

TEST(PackageLayout, OneWorldFollowsAnotherAndOnlyTheFirstHasWhatBothUse)
{
    HandMadeRoot root;
    root.Add("asset://brick.png", AssetType::Texture);
    for (const char* zone : { "b1", "a2", "a1" })
        root.AddScene(std::format("asset://{}.smap", zone), { "asset://brick.png" });
    HandMadeWorld first{ 1, 2 };
    first.World.Zones[0].CookedSceneRef.Path = "asset://a1.smap";
    first.World.Zones[1].CookedSceneRef.Path = "asset://a2.smap";
    HandMadeWorld second{ 1 };
    second.World.Zones[0].CookedSceneRef.Path = "asset://b1.smap";
    root.AddWorld("asset://a.swmap", first);
    root.AddWorld("asset://b.swmap", second);
    EXPECT_EQ(root.Runs(), (std::vector<Paths>{ { "asset://a.swmap", "asset://b.swmap" },
                                                { "asset://a1.smap", "asset://brick.png" }, { "asset://a2.smap" },
                                                { "asset://b1.smap" } }));
}

TEST(PackageLayout, AZonesSidecarsStandWithIt)
{
    HandMadeRoot root;
    SmapSidecars sidecars;
    sidecars.Collision = SmapCollision{ .Shape = { AssetType::Collision, "asset://z.scol" } };
    sidecars.Probes = AssetRef{ AssetType::ProbeVolume, "asset://z.sprobe" };
    root.Add("asset://z.scol", AssetType::Collision);
    root.Add("asset://z.sprobe", AssetType::ProbeVolume);
    root.Add("asset://z.smap", AssetType::Scene, SceneNaming({}, sidecars));
    EXPECT_EQ(root.Runs(), (std::vector<Paths>{ { "asset://z.smap", "asset://z.scol", "asset://z.sprobe" } }));
}

// A scene that other scenes place is no level, and stands with the first level that needs it.
TEST(PackageLayout, APrefabStandsWithTheLevelThatPlacesItAndSoDoesWhatItPlaces)
{
    HandMadeRoot root;
    root.AddScene("asset://bulb.smap", { "asset://lamp.smap" });
    root.AddScene("asset://lamp.smap", { "asset://bulb.smap" });
    root.AddScene("asset://level.smap", { "asset://lamp.smap" });
    EXPECT_EQ(root.Runs(), (std::vector<Paths>{ { "asset://level.smap", "asset://lamp.smap", "asset://bulb.smap" } }));
}

// The registry has it at the path of the one it replaced.
TEST(PackageLayout, WhatReplacesAnotherMountsAssetStandsWithTheLevelsThatUseIt)
{
    HandMadeRoot root;
    const ContentMountId base = root.Mounted.Registry.AddMount("/base").value();
    const ContentMountId mod = root.Mounted.Registry.AddMount("/mod").value();
    ASSERT_TRUE(root.Mounted.Registry.Register({ .Type = AssetType::Material, .SourceKind = AssetSourceKind::File,
                                                 .Path = "asset://wall.smat", .Id = AssetId{ 0xc1 }, .Mount = base }));
    const std::shared_ptr<const IAssetContent> wall =
        MemoryContent(std::string_view(R"({ "version": 2, "base_color_texture": "asset://new.png" })"));
    ASSERT_TRUE(root.Mounted.Registry.Register({ .Type = AssetType::Material, .SourceKind = AssetSourceKind::File,
                                                 .Path = "asset://mine.smat", .Content = wall, .Mount = mod,
                                                 .Overrides = AssetId{ 0xc1 } }));
    root.Assets.push_back({ .Entry = { .Path = "asset://mine.smat", .Type = AssetType::Material,
                                       .Overrides = AssetId{ 0xc1 } }, .Content = wall });
    root.Add("asset://new.png", AssetType::Texture);
    root.AddScene("asset://level.smap", { "asset://wall.smat" });
    EXPECT_EQ(root.Runs(), (std::vector<Paths>{ { "asset://level.smap", "asset://mine.smat", "asset://new.png" } }));
}

TEST(PackageLayout, WhatNoLevelNamesComesFirst)
{
    HandMadeRoot root;
    root.AddScene("asset://level.smap");
    root.Add("asset://menu.png", AssetType::Texture);
    root.Add("asset://menu.smat", AssetType::Material, R"({ "version": 2, "base_color_texture": "asset://menu.png" })");
    const std::vector<Paths> runs = root.Runs();
    ASSERT_EQ(runs.size(), 2u);
    EXPECT_EQ(runs[0], (Paths{ "asset://menu.png", "asset://menu.smat" }));
}

TEST(PackageLayout, EveryAssetIsPackagedOnceWhateverItSaysItUses)
{
    HandMadeRoot root;
    root.Add("asset://broken.smap", AssetType::Scene, "not a scene");
    root.Add("asset://broken.swmap", AssetType::World, "not a world");
    root.Add("asset://unknown.sdata", AssetType::Data, R"({ "type": "game.only", "version": 1 })");
    root.AddScene("asset://level.smap", { "asset://gone.png", "asset://unknown.sdata" });
    Paths packaged;
    for (const Paths& run : root.Runs())
        packaged.insert(packaged.end(), run.begin(), run.end());
    std::ranges::sort(packaged);
    EXPECT_EQ(packaged, (Paths{ "asset://broken.smap", "asset://broken.swmap", "asset://level.smap", "asset://unknown.sdata" }));
    EXPECT_EQ(root.Log.Count(LogLevel::Warning, "do not say what they use"), 1u) << "said once, however many there are";
}

TEST(PackageLayout, AssetsFollowInTheOrderTheirUserNamesThem)
{
    HandMadeWorld world{ 4, 2, 9, 7 };
    world.Door(4, 7);
    world.Door(4, 2);
    HandMadeRoot root;
    for (const int zone : { 9, 7, 4, 2 })
        root.AddScene(std::format("asset://{}.smap", zone), { "asset://a.png", "asset://b.png" });
    root.Add("asset://b.png", AssetType::Texture);
    root.Add("asset://a.png", AssetType::Texture);
    root.AddWorld("asset://w.swmap", world);
    EXPECT_EQ(root.Runs(), (std::vector<Paths>{ { "asset://w.swmap" },
                                                { "asset://4.smap", "asset://a.png", "asset://b.png" },
                                                { "asset://7.smap" }, { "asset://2.smap" }, { "asset://9.smap" } }));
}
