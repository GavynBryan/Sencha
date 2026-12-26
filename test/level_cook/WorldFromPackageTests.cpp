// A cooked world plays from packages once the folder it was cooked in is gone.

#include "CookedHalls.h"
#include "ScriptedGame.h"

#include "../support/PackageFiles.h"

#include <app/Engine.h>
#include <app/RuntimeContent.h>
#include <assets/package/PackageGroups.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

namespace
{
// The halls by package group, and nothing else of them on disk.
struct PackagedHalls
{
    PackagedHalls()
        : Folder(std::filesystem::temp_directory_path()
                 / ("sencha_packaged_halls_" + std::to_string(std::random_device{}())))
    {
        std::filesystem::create_directories(Folder);
        const CookedHalls halls;
        First = halls.First;
        Second = halls.Second;
        PackageByGroup(halls.Root, DefaultPackageGroups(), Folder);
    }
    ~PackagedHalls()
    {
        std::error_code ec;
        std::filesystem::remove_all(Folder, ec);
    }
    PackagedHalls(const PackagedHalls&) = delete;
    PackagedHalls& operator=(const PackagedHalls&) = delete;

    [[nodiscard]] std::string Package(std::string_view group) const
    {
        return (Folder / (std::string(group) + ".spak")).string();
    }

    std::filesystem::path Folder;
    ZoneId First;
    ZoneId Second;
};

const PackagedHalls& Halls()
{
    static const PackagedHalls halls;
    return halls;
}

struct Walked
{
    bool Finished = false;
    std::vector<std::string> Complaints;
    CollisionCount Left;
    bool HasProbes = false;
};

Walked WalkOver(const std::vector<std::string>& packages, int taskThreads)
{
    HallsWalk walk(Halls().First, Halls().Second);
    Walked walked;
    walked.Left = ScriptedGame::Run(
        [&](EngineRuntimeConfig& config) { ConfigureHalls(config, packages, taskThreads); },
        [&](ScriptedGame& game) {
            const auto& records = game.GetEngine().Content().Assets().Registry.Records();
            walked.HasProbes = std::ranges::any_of(
                records, [](const auto& asset) { return asset.second.Type == AssetType::ProbeVolume; });
            return walk.Frame(game);
        });
    walked.Finished = walk.Finished();
    walked.Complaints = walk.Complaints;
    return walked;
}

class WorldFromPackageOnTaskThreads : public ::testing::TestWithParam<int>
{
};
INSTANTIATE_TEST_SUITE_P(Threads, WorldFromPackageOnTaskThreads, ::testing::Values(0, 1, 4));
} // namespace

TEST_P(WorldFromPackageOnTaskThreads, ItsZonesStreamAsTheFocusMoves)
{
    const Walked walked = WalkOver({ Halls().Package("shared"), Halls().Package("client") }, GetParam());
    EXPECT_TRUE(walked.Finished);
    EXPECT_EQ(walked.Left, CollisionCount{});
    EXPECT_EQ(walked.Complaints, std::vector<std::string>{});
    EXPECT_TRUE(walked.HasProbes);
}

// As a dedicated server has it: what only a client reads is listed and is nowhere on the disk.
TEST_P(WorldFromPackageOnTaskThreads, TheSharedGroupAloneIsEnoughForAServer)
{
    const Walked walked = WalkOver({ Halls().Package("shared") }, GetParam());
    EXPECT_TRUE(walked.Finished);
    EXPECT_EQ(walked.Left, CollisionCount{});
    EXPECT_EQ(walked.Complaints, std::vector<std::string>{});
    EXPECT_FALSE(walked.HasProbes);
}
