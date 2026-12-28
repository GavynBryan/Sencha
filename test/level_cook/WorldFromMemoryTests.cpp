// A cooked world loads and streams through whichever mount holds it. Its files are read into memory and
// deleted first, so nothing here can be found by a path on disk.

#include "CookedHalls.h"
#include "ScriptedGame.h"

#include "document/DocumentSerialization.h"

#include "../support/CapturedLog.h"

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
#include <zone/CookedWorldFile.h>
#include <zone/WorldPartitionManifest.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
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

    [[nodiscard]] bool Read(std::vector<std::byte>& out, std::string&) const override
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

// What one cook of the halls published, and nothing of it left on disk.
struct HeldHalls
{
    HeldHalls()
    {
        const CookedHalls halls;
        First = halls.First;
        Second = halls.Second;
        LoggingProvider logging;
        RuntimeAssets assets(logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{});
        EXPECT_EQ(MountContentRoot(halls.Root, assets).Error, "");
        for (const auto& [path, record] : assets.Registry.Records())
        {
            std::vector<std::byte> bytes;
            std::string why;
            if (record.SourceKind == AssetSourceKind::File && ReadAssetBytes(record, bytes, why))
                Content.push_back({ record.Type, record.Id, path, std::move(bytes) });
        }
    }

    ZoneId First;
    ZoneId Second;
    HeldContent Content;
};

const HeldHalls& Halls()
{
    static const HeldHalls halls;
    return halls;
}

using MountInto = std::function<void(AssetRegistry&)>;

CollisionCount RunOver(const MountInto& mount, ScriptedGame::Script script, int taskThreads = 1)
{
    return ScriptedGame::Run([taskThreads](EngineRuntimeConfig& config) { ConfigureHalls(config, {}, taskThreads); },
                             std::move(script),
                             [&](ScriptedGame& game) { mount(game.GetEngine().Content().Assets().Registry); });
}

// Registers `content` as its one mount's.
MountInto Alone(HeldContent content, std::shared_ptr<ReadPaths> reads = std::make_shared<ReadPaths>())
{
    return [content = std::move(content), reads = std::move(reads)](AssetRegistry& registry) {
        Register(registry, content, registry.AddMount("memory/game").value(), reads);
    };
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
    const HeldHalls& halls = Halls();
    const auto reads = std::make_shared<ReadPaths>();
    HallsWalk walk(halls.First, halls.Second);
    const CollisionCount left =
        RunOver(Alone(halls.Content, reads), [&](ScriptedGame& game) { return walk.Frame(game); }, GetParam());

    EXPECT_TRUE(walk.Finished());
    EXPECT_EQ(left, CollisionCount{});
    EXPECT_EQ(walk.Complaints, std::vector<std::string>{});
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
