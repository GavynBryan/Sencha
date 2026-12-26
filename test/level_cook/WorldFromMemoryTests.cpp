// A cooked world loads and streams through whichever mount holds it. Its files are read into memory and
// deleted first, so nothing here can be found by a path on disk.

#include "ScriptedGame.h"

#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "cook/WorldCook.h"
#include "document/WorldDocument.h"

#include "../support/CapturedLog.h"
#include "../support/NavigationSettingsFixture.h"
#include "../support/CookedContent.h"

#include <app/Engine.h>
#include <app/LevelChange.h>
#include <app/LoadedLevel.h>
#include <app/RuntimeContent.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetContent.h>
#include <core/assets/AssetRecord.h>
#include <core/assets/AssetRef.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <jobs/AsyncTaskQueue.h>
#include <navigation/ZoneNavigation.h>
#include <render/IrradianceVolumeComponent.h>
#include <world/RuntimeWorld.h>
#include <zone/CookedWorldFile.h>
#include <zone/WorldPartitionManifest.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
namespace fs = std::filesystem;

constexpr std::string_view kWorldPath = "asset://worlds/test.swmap";

// The path of every asset whose bytes were asked for, by any thread.
class ReadPaths
{
public:
    void Add(const std::string& path)
    {
        const std::scoped_lock lock(Guard);
        Paths.insert(path);
    }

    [[nodiscard]] bool HasOneEndingWith(std::string_view ending) const
    {
        const std::scoped_lock lock(Guard);
        return std::ranges::any_of(Paths, [&](const std::string& path) { return path.ends_with(ending); });
    }

private:
    mutable std::mutex Guard;
    std::set<std::string> Paths;
};

class WatchedBytes final : public IAssetContent
{
public:
    WatchedBytes(std::string path, std::vector<std::byte> bytes, std::shared_ptr<ReadPaths> reads)
        : Path(std::move(path))
        , Bytes(std::move(bytes))
        , Reads(std::move(reads))
    {
    }

    [[nodiscard]] bool Read(std::vector<std::byte>& out) const override
    {
        Reads->Add(Path);
        out = Bytes;
        return true;
    }

private:
    std::string Path;
    std::vector<std::byte> Bytes;
    std::shared_ptr<ReadPaths> Reads;
};

struct HeldAsset
{
    AssetType Type = AssetType::Unknown;
    AssetId Id;
    std::string Path;
    std::vector<std::byte> Bytes;
};

using HeldContent = std::vector<HeldAsset>;

HeldAsset& Held(HeldContent& content, std::string_view path)
{
    return *std::ranges::find(content, path, &HeldAsset::Path);
}

WorldPartitionManifest WorldIn(HeldContent& content)
{
    WorldPartitionManifest world;
    std::string error;
    EXPECT_TRUE(DecodeCookedWorld(Held(content, kWorldPath).Bytes, world, &error)) << error;
    return world;
}

void Register(AssetRegistry& registry, const HeldContent& content, ContentMountId mount,
              const std::shared_ptr<ReadPaths>& reads)
{
    for (const HeldAsset& asset : content)
        EXPECT_TRUE(registry.Register(AssetRecord{
            .Type = asset.Type,
            .SourceKind = AssetSourceKind::File,
            .Path = asset.Path,
            .Content = std::make_shared<WatchedBytes>(asset.Path, asset.Bytes, reads),
            .Id = asset.Id,
            .Mount = mount,
        })) << asset.Path;
}

// A floor to stand on and light probes over it.
void AddLitFloor(EditorDocument& document, float x)
{
    EditorScene& scene = document.GetScene();
    scene.CreateBrush(Vec3d{ x, -0.5f, 5 }, Vec3d{ 5, 0.5f, 5 });
    IrradianceVolumeComponent volume;
    volume.HalfExtents = Vec3d(1.0f, 1.0f, 1.0f);
    volume.CellSize = 1.0f;
    scene.GetRegistry().Components.AddComponent(scene.CreateEntity(Vec3d{ x, 2, 5 }), volume);
    document.MarkDirty();
}

// What one cook of a world with a world scene and two zones, 100 m apart, published.
struct CookedHalls
{
    CookedHalls()
    {
        RegisterDocumentSerializers();
        const fs::path root = fs::temp_directory_path()
            / ("sencha_world_from_memory_" + std::to_string(std::random_device{}()));
        fs::remove_all(root);
        fs::create_directories(root / "materials/dev");
        std::ofstream(root / "materials/dev/gray.smat") << R"({"version": 2})";
        WriteTestNavigationSettings(root);

        LoggingProvider logging;
        WorldDocument world(logging);
        world.NewWorld("Halls");
        AddLitFloor(world.WorldSceneDocument(), 50);
        First = world.FocusZone();
        AddLitFloor(world.FocusDocument(), 5);
        Second = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
        EXPECT_TRUE(world.SetZoneBounds(First, Aabb3d::FromMinMax(Vec3d{ 0, -1, 0 }, Vec3d{ 10, 4, 10 })));
        EXPECT_TRUE(world.SetZoneBounds(Second, Aabb3d::FromMinMax(Vec3d{ 100, -1, 0 }, Vec3d{ 110, 4, 10 })));
        EXPECT_TRUE(world.SetFocusZone(Second));
        AddLitFloor(world.FocusDocument(), 105);
        EXPECT_TRUE(world.SaveWorldAs((root / "test.sworld").string()));
        const WorldCookResult cooked = CookWorld(world, root, logging, nullptr);
        EXPECT_TRUE(cooked.Success) << cooked.Error;

        RuntimeAssets assets(logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{});
        ListAndMount(root, assets, logging);
        for (const auto& [path, record] : assets.Registry.Records())
            if (std::vector<std::byte> bytes; record.SourceKind == AssetSourceKind::File && ReadAssetBytes(record, bytes))
                Content.push_back({ record.Type, record.Id, path, std::move(bytes) });
        fs::remove_all(root);
    }

    ZoneId First;
    ZoneId Second;
    HeldContent Content;
};

const CookedHalls& Halls()
{
    static const CookedHalls halls;
    return halls;
}

using MountInto = std::function<void(AssetRegistry&)>;

CollisionCount RunOver(const MountInto& mount, ScriptedGame::Script script, int taskThreads = 1)
{
    return ScriptedGame::Run(
        [taskThreads](EngineRuntimeConfig& config) {
            config.ContentRoots.clear();
            config.AsyncTaskThreadCount = taskThreads;
            // Only the focus zone is wanted, and one that is not goes at once.
            config.StreamingHopCount = 0;
            config.StreamingLingerSeconds = 0.0;
        },
        std::move(script), [&](ScriptedGame& game) { mount(game.GetEngine().Content().Assets().Registry); });
}

// Registers `content` as its one mount's.
MountInto Alone(HeldContent content, std::shared_ptr<ReadPaths> reads = std::make_shared<ReadPaths>())
{
    return [content = std::move(content), reads = std::move(reads)](AssetRegistry& registry) {
        Register(registry, content, registry.AddMount("memory/game").value(), reads);
    };
}

bool IsThere(ScriptedGame& game, ZoneId zone) { return game.GetEngine().World().FindZone(zone) != nullptr; }

// One frame of a load, until `zone` is the only one there.
bool HasSettledOn(ScriptedGame& game, ZoneId zone, ZoneId other)
{
    // With no task thread to do the work, this one does.
    if (AsyncTaskQueue& tasks = game.GetEngine().Tasks(); tasks.WorkerCount() == 0)
        (void)tasks.PumpWork();
    return game.Level().PlayZone() == zone && game.Level().Residency() == LevelResidency::Resident && !IsThere(game, other);
}

class WorldFromMemoryOnTaskThreads : public ::testing::TestWithParam<int>
{
};
INSTANTIATE_TEST_SUITE_P(Threads, WorldFromMemoryOnTaskThreads, ::testing::Values(0, 2));

class WorldFromMemoryInMount : public ::testing::TestWithParam<std::size_t>
{
};
INSTANTIATE_TEST_SUITE_P(Mounts, WorldFromMemoryInMount, ::testing::Values(0u, 1u, 2u));
} // namespace

TEST_P(WorldFromMemoryOnTaskThreads, ItsZonesStreamAsTheFocusMoves)
{
    const CookedHalls& halls = Halls();
    const auto reads = std::make_shared<ReadPaths>();
    CapturedLog* log = nullptr;
    std::vector<std::string> errors;
    const std::vector<ZoneId> route{ halls.First, halls.Second, halls.First };
    std::size_t reached = 0;

    const CollisionCount left = RunOver(
        Alone(halls.Content, reads),
        [&](ScriptedGame& game) {
            LoadedLevel& level = game.Level();
            if (!level.IsLoaded())
            {
                log = &game.GetEngine().Logging().AddSink<CapturedLog>();
                EXPECT_TRUE(level.LoadWorld("test", halls.First).Succeeded());
                EXPECT_EQ(game.CountCollision(), (CollisionCount{ .Colliders = 1, .Shapes = 1 })) << "its world scene's";
            }
            const ZoneId zone = route[reached];
            if (!HasSettledOn(game, zone, zone == halls.First ? halls.Second : halls.First))
                return ScriptedGame::Step::Again;
            EXPECT_EQ(game.CountCollision(), (CollisionCount{ .Colliders = 2, .Shapes = 2 })) << "stop " << reached;
            EXPECT_NE(FindZoneNavigation(game.GetEngine().World(), zone), nullptr) << "stop " << reached;
            if (++reached < route.size())
            {
                EXPECT_TRUE(level.FocusZone(route[reached]).Succeeded());
                return ScriptedGame::Step::Again;
            }
            errors = log->Errors();
            return ScriptedGame::Step::Done;
        },
        GetParam());

    EXPECT_EQ(reached, route.size());
    EXPECT_EQ(left, CollisionCount{});
    EXPECT_EQ(errors, std::vector<std::string>{});
    EXPECT_TRUE(std::ranges::any_of(halls.Content, [](const HeldAsset& a) { return a.Path.ends_with(".sprobe"); }));
    EXPECT_FALSE(reads->HasOneEndingWith(".sprobe")) << "nothing here draws with them";
    EXPECT_TRUE(reads->HasOneEndingWith(".scol"));
}

TEST_P(WorldFromMemoryInMount, AWorldLoadsFromAnyOfThem)
{
    const MountInto mount = [](AssetRegistry& registry) {
        std::vector<ContentMountId> mounts;
        for (const char* root : { "memory/game", "memory/mod", "memory/another_mod" })
            mounts.push_back(registry.AddMount(root).value());
        Register(registry, Halls().Content, mounts[GetParam()], std::make_shared<ReadPaths>());
    };
    (void)RunOver(mount, [](ScriptedGame& game) {
        LoadedLevel& level = game.Level();
        if (!level.IsLoaded())
        {
            EXPECT_TRUE(level.IsCooked({ .Kind = LevelKind::World, .Name = "test" }));
            EXPECT_TRUE(level.LoadWorld("test", Halls().First).Succeeded());
        }
        return HasSettledOn(game, Halls().First, Halls().Second) ? ScriptedGame::Step::Done : ScriptedGame::Step::Again;
    });
}

TEST(WorldFromMemory, ALaterMountsWorldReplacesAnEarlierOnes)
{
    HeldContent base = Halls().Content;
    HeldContent mod{ Held(base, kWorldPath) };
    WorldPartitionManifest renamed = WorldIn(mod);
    renamed.Name = "Halls, modded";
    mod[0].Bytes = EncodeCookedWorld(renamed);

    const MountInto mount = [&](AssetRegistry& registry) {
        const ContentMountId game = registry.AddMount("memory/game").value();
        const ContentMountId later = registry.AddMount("memory/mod").value();
        // The mount decides, not which was registered last.
        Register(registry, mod, later, std::make_shared<ReadPaths>());
        Register(registry, base, game, std::make_shared<ReadPaths>());
    };
    (void)RunOver(mount, [](ScriptedGame& game) {
        if (!game.Level().IsLoaded())
        {
            EXPECT_TRUE(game.Level().LoadWorld("test", Halls().First).Succeeded());
            EXPECT_EQ(game.Level().Manifest()->Name, "Halls, modded");
        }
        return HasSettledOn(game, Halls().First, Halls().Second) ? ScriptedGame::Step::Done : ScriptedGame::Step::Again;
    });
}

TEST(WorldFromMemory, ASceneThatMovedIsFoundByItsId)
{
    HeldContent content = Halls().Content;
    WorldPartitionManifest world = WorldIn(content);
    const auto forgetPath = [&](AssetRef& scene) {
        scene.Id = Held(content, scene.Path).Id;
        EXPECT_TRUE(scene.Id.IsValid());
        scene.Path = "asset://levels/moved_away.smap";
    };
    forgetPath(world.CookedWorldSceneRef);
    for (ZoneHeader& zone : world.Zones)
        forgetPath(zone.CookedSceneRef);
    Held(content, kWorldPath).Bytes = EncodeCookedWorld(world);

    (void)RunOver(Alone(std::move(content)), [](ScriptedGame& game) {
        if (!game.Level().IsLoaded())
        {
            EXPECT_TRUE(game.Level().LoadWorld("test", Halls().First).Succeeded());
        }
        if (!HasSettledOn(game, Halls().First, Halls().Second))
            return ScriptedGame::Step::Again;
        EXPECT_EQ(game.CountCollision(), (CollisionCount{ .Colliders = 2, .Shapes = 2 }));
        return ScriptedGame::Step::Done;
    });
}

TEST(WorldFromMemory, AWorldThatCannotBeReadLeavesNothingLoaded)
{
    const auto refusalOver = [](HeldContent content) {
        std::string refusal;
        const CollisionCount left = RunOver(Alone(std::move(content)), [&](ScriptedGame& game) {
            const ConsoleResult result = game.Level().LoadWorld("test", std::nullopt);
            EXPECT_FALSE(result.Succeeded());
            EXPECT_FALSE(game.Level().IsLoaded());
            EXPECT_EQ(game.CountCollision(), CollisionCount{});
            refusal = result.Output.empty() ? std::string() : result.Output[0].Text;
            return ScriptedGame::Step::Done;
        });
        EXPECT_EQ(left, CollisionCount{});
        return refusal;
    };

    HeldContent damaged = Halls().Content;
    Held(damaged, kWorldPath).Bytes.pop_back();
    EXPECT_NE(refusalOver(std::move(damaged)).find(kWorldPath), std::string::npos);

    HeldContent missing = Halls().Content;
    const std::string worldScene = WorldIn(missing).CookedWorldSceneRef.Path;
    std::erase_if(missing, [&](const HeldAsset& asset) { return asset.Path == worldScene; });
    EXPECT_NE(refusalOver(std::move(missing)).find(worldScene), std::string::npos);

    HeldContent notAScene = Halls().Content;
    Held(notAScene, worldScene).Bytes.resize(8);
    EXPECT_NE(refusalOver(std::move(notAScene)).find(worldScene), std::string::npos);
}

TEST(WorldFromMemory, AWorldLoadsAfterOneThatWasRefusedAndAgainInPlaceOfItself)
{
    HeldContent content = Halls().Content;
    HeldAsset broken = Held(content, kWorldPath);
    broken.Path = "asset://worlds/broken.swmap";
    broken.Id = {};
    broken.Bytes.pop_back();
    content.push_back(broken);

    int arrivals = 0;
    const CollisionCount left = RunOver(Alone(std::move(content)), [&](ScriptedGame& game) {
        LevelChange& changes = game.GetEngine().LevelChanges();
        if (arrivals == 0 && !game.Level().IsLoaded())
        {
            EXPECT_FALSE(game.Level().LoadWorld("broken", std::nullopt).Succeeded());
            EXPECT_TRUE(game.Level().LoadWorld("test", Halls().First).Succeeded());
        }
        if (changes.Status() == LevelChangeStatus::Pending || !HasSettledOn(game, Halls().First, Halls().Second))
            return ScriptedGame::Step::Again;
        EXPECT_EQ(game.CountCollision(), (CollisionCount{ .Colliders = 2, .Shapes = 2 })) << "arrival " << arrivals;
        if (++arrivals == 2)
            return ScriptedGame::Step::Done;
        EXPECT_EQ(changes.Request(LevelChangeRequest::Travel({ .Kind = LevelKind::World, .Name = "test" },
                                                             LevelMemory::Authored).Focused(Halls().First)),
                  LevelChangeAdmission::Accepted);
        return ScriptedGame::Step::Again;
    });
    EXPECT_EQ(arrivals, 2);
    EXPECT_EQ(left, CollisionCount{});
}

TEST(WorldFromMemory, AZoneWhoseSceneIsInNoMountIsNamedAndTheOthersStillStream)
{
    HeldContent content = Halls().Content;
    const WorldPartitionManifest world = WorldIn(content);
    const std::string lost = std::ranges::find(world.Zones, Halls().Second, &ZoneHeader::Id)->CookedSceneRef.Path;
    std::erase_if(content, [&](const HeldAsset& asset) { return asset.Path == lost; });

    CapturedLog* log = nullptr;
    bool wentBack = false;
    (void)RunOver(Alone(std::move(content)), [&](ScriptedGame& game) {
        LoadedLevel& level = game.Level();
        if (!level.IsLoaded())
        {
            log = &game.GetEngine().Logging().AddSink<CapturedLog>();
            EXPECT_TRUE(level.LoadWorld("test", Halls().Second).Succeeded());
        }
        if (!wentBack && log->Count(LogLevel::Error, lost) == 0)
            return ScriptedGame::Step::Again;
        if (!wentBack)
        {
            wentBack = true;
            EXPECT_TRUE(level.FocusZone(Halls().First).Succeeded());
        }
        return HasSettledOn(game, Halls().First, Halls().Second) ? ScriptedGame::Step::Done : ScriptedGame::Step::Again;
    });
    EXPECT_TRUE(wentBack);
}
