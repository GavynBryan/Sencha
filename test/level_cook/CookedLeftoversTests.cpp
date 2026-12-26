#include "cook/CookGraph.h"
#include "cook/CookReceipt.h"
#include "cook/CookStepCache.h"
#include "cook/CookedLeftovers.h"

#include <assets/cook/CookedCache.h>
#include <core/assets/ContentManifest.h>
#include <core/io/FileBytes.h>
#include <core/json/JsonStringify.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>

#include "../support/CookedContent.h"
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <vector>

namespace
{
namespace fs = std::filesystem;

class CookedLeftoversTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        Root = fs::temp_directory_path() / ("sencha_leftovers_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        fs::remove_all(Root);
        Write("levels/hall.sscene");
    }
    void TearDown() override
    {
        std::error_code ec;
        fs::remove_all(Root, ec);
    }

    fs::path Write(const std::string& file, std::string_view text = "x")
    {
        fs::create_directories((Root / file).parent_path());
        EXPECT_TRUE(WriteFileText(Root / file, text));
        return Root / file;
    }

    // `daysAgo` it was last used.
    fs::path KeepBake(std::string_view source, std::uint64_t fingerprint, int daysAgo, std::uint32_t versionsBehind = 0)
    {
        const CookStepReceipt step{
            .StepId = std::string(CookStepIds::DirectLightmap),
            .Version = FindDocumentCookStep(CookStepIds::DirectLightmap)->Version - versionsBehind,
            .InputFingerprint = fingerprint,
        };
        const fs::path folder =
            CookStateFolder(Root, source) / CookStepIds::DirectLightmap / std::format("{:016x}", fingerprint);
        fs::create_directories(folder);
        EXPECT_TRUE(WriteFileText(CookStateFolder(Root, source) / "source.txt", source));
        EXPECT_TRUE(WriteFileText(folder / "step.json", JsonStringify(WriteCookStepReceipt(step), true)));
        fs::last_write_time(folder / "step.json", fs::file_time_type::clock::now() - std::chrono::days(daysAgo));
        return folder;
    }

    void Record(const std::string& source, const std::string& artifact)
    {
        CookedCacheIndex index;
        (void)CookedCacheIndex::LoadFromFile(IndexFile(), index);
        index.Put({ .SourceRelPath = source,
                    .InputFingerprint = 1,
                    .Artifacts = { { "asset://" + artifact, ".cooked/" + artifact, AssetType::Scene, 1 } } });
        fs::create_directories(Root / ".cooked");
        ASSERT_TRUE(index.SaveToFile(IndexFile()));
        Write(".cooked/" + artifact);
    }

    [[nodiscard]] std::string IndexFile() const { return (Root / ".cooked/index.json").generic_string(); }

    [[nodiscard]] std::vector<FileLock> Open() { return ClearAndHoldCookedFolders({ &Root, 1 }, Logging.GetLogger<CookedLeftoversTest>()); }

    fs::path Root;
    LoggingProvider Logging;
};
} // namespace

TEST_F(CookedLeftoversTest, OpeningAProjectClearsWhatAGoneLevelPublished)
{
    Record("levels/hall.sscene", "levels/hall.smap");
    Record("levels/gone.sscene", "levels/gone.smap");
    const fs::path backup = Write(".cooked/levels/gone.smap.2026-10-18.bak");

    ASSERT_EQ(Open().size(), 1u);

    EXPECT_TRUE(fs::exists(Root / ".cooked/levels/hall.smap"));
    EXPECT_FALSE(fs::exists(Root / ".cooked/levels/gone.smap"));
    EXPECT_FALSE(fs::exists(backup));
    const AssetRegistry game = MountedByAGame(Root, Logging);
    EXPECT_TRUE(game.Contains("asset://levels/hall.smap"));
    EXPECT_FALSE(game.Contains("asset://levels/gone.smap"));
    CookedCacheIndex index;
    ASSERT_TRUE(CookedCacheIndex::LoadFromFile(IndexFile(), index));
    EXPECT_EQ(index.Size(), 1u);
}

TEST_F(CookedLeftoversTest, WhatNoEntryNamesIsClearedAndTheCooksOwnFilesStay)
{
    Record("levels/hall.sscene", "levels/hall.smap");
    const fs::path oldCell = Write(".cooked/levels/hall/cell_0_0_0.smesh");
    const fs::path oldClip = Write(".cooked/meshes/rifle/fire.sanim");
    const fs::path keep = Write(".cooked/.gitkeep");
    const fs::path bake = KeepBake("levels/hall.sscene", 1, 0);

    (void)Open();

    EXPECT_TRUE(fs::exists(Root / ".cooked/levels/hall.smap"));
    EXPECT_FALSE(fs::exists(oldCell));
    EXPECT_FALSE(fs::exists(oldClip));
    EXPECT_FALSE(fs::exists(Root / ".cooked/levels/hall"));
    EXPECT_FALSE(fs::exists(Root / ".cooked/meshes"));
    EXPECT_TRUE(fs::exists(Root / ".cooked/levels"));
    EXPECT_TRUE(fs::exists(keep));
    EXPECT_TRUE(fs::exists(bake));
    EXPECT_TRUE(fs::exists(IndexFile()));
    EXPECT_TRUE(fs::exists(Root / ".cooked" / kContentManifestFileName));
    EXPECT_TRUE(fs::exists(Root / ".cooked/.lock"));
}

TEST_F(CookedLeftoversTest, AnIndexThatCannotBeReadClearsNothingPublished)
{
    Write(".cooked/index.json", "{ \"version\": 1 }");
    const fs::path gone = Write(".cooked/levels/gone.smap");
    const fs::path bake = KeepBake("levels/hall.sscene", 1, 0);

    (void)Open();

    EXPECT_TRUE(fs::exists(gone));
    EXPECT_TRUE(fs::exists(bake));
}

TEST_F(CookedLeftoversTest, ACookedFolderWithNoSourceBesideItIsLeftAsItIs)
{
    Record("levels/shipped.sscene", "levels/shipped.smap");
    const fs::path unnamed = Write(".cooked/levels/shipped/cell_0_0_0.smesh");
    (void)Open();
    EXPECT_TRUE(fs::exists(Root / ".cooked/levels/shipped.smap"));
    EXPECT_TRUE(fs::exists(unnamed));
}

TEST_F(CookedLeftoversTest, ALevelInAnotherContentRootKeepsWhatItPublished)
{
    const fs::path shared = Root / "shared";
    Write("shared/levels/there.sscene");
    Record("levels/hall.sscene", "levels/hall.smap");
    Record("levels/there.sscene", "levels/there.smap");
    const fs::path bake = KeepBake("levels/there.sscene", 1, 0);

    const fs::path roots[] = { Root, shared };
    EXPECT_EQ(ClearAndHoldCookedFolders(roots, Logging.GetLogger<CookedLeftoversTest>()).size(), 2u);

    EXPECT_TRUE(fs::exists(Root / ".cooked/levels/there.smap"));
    EXPECT_TRUE(fs::exists(bake));
}

TEST_F(CookedLeftoversTest, NothingIsGoneWhileAContentRootIsAway)
{
    Record("levels/hall.sscene", "levels/hall.smap");
    Record("levels/shared.sscene", "levels/shared.smap");
    const fs::path away = Root / "not_there";
    const std::vector<fs::path> roots{ away, Root };

    EXPECT_EQ(ClearAndHoldCookedFolders(roots, Logging.GetLogger<CookedLeftoversTest>()).size(), 1u);

    EXPECT_TRUE(fs::exists(Root / ".cooked/levels/shared.smap"));
    EXPECT_FALSE(fs::exists(away));
}

TEST_F(CookedLeftoversTest, KeptBakesOfAGoneLevelAndUnfinishedCooksAreCleared)
{
    const fs::path live = KeepBake("levels/hall.sscene", 1, 0);
    const fs::path gone = KeepBake("levels/gone.sscene", 1, 0);
    const fs::path loose = Write(".cooked/.cook-state/00ff.json");
    const fs::path unfinished = Write(".cooked/.staging/00ff_1/files/a.stex");

    (void)Open();

    EXPECT_TRUE(fs::exists(live));
    EXPECT_FALSE(fs::exists(gone));
    EXPECT_FALSE(fs::exists(loose));
    EXPECT_FALSE(fs::exists(unfinished));
}

TEST_F(CookedLeftoversTest, NothingIsClearedWhileAnotherHasTheProjectOpen)
{
    Record("levels/hall.sscene", "levels/hall.smap");
    Record("levels/gone.sscene", "levels/gone.smap");
    const std::optional<FileLock> other = FileLock::Share(Root / ".cooked/.lock");
    ASSERT_TRUE(other);

    EXPECT_EQ(Open().size(), 1u);
    EXPECT_TRUE(fs::exists(Root / ".cooked/levels/gone.smap"));
}

TEST_F(CookedLeftoversTest, AProjectHeldOpenIsNotClearedByTheNext)
{
    const std::vector<FileLock> first = Open();
    Record("levels/hall.sscene", "levels/hall.smap");
    Record("levels/gone.sscene", "levels/gone.smap");

    (void)Open();
    EXPECT_TRUE(fs::exists(Root / ".cooked/levels/gone.smap"));
}

TEST_F(CookedLeftoversTest, FourBakesOfAStepAreKeptAndTheOneUsedLongestAgoGoes)
{
    std::vector<fs::path> bakes;
    for (int i = 0; i < static_cast<int>(kMaxKeptBakes); ++i)
        bakes.push_back(KeepBake("levels/hall.sscene", 1 + i, i));
    EXPECT_EQ(DeleteSurplusKeptSteps(CookStateFolder(Root, "levels/hall.sscene")), 0u);
    for (const fs::path& bake : bakes)
        EXPECT_TRUE(fs::exists(bake)) << bake;

    // The oldest is used again, so the one before it is now the oldest.
    MarkKeptStepUsed(Root, "levels/hall.sscene", CookStepIds::DirectLightmap, kMaxKeptBakes);
    KeepBake("levels/hall.sscene", 99, 0);
    EXPECT_GT(DeleteSurplusKeptSteps(CookStateFolder(Root, "levels/hall.sscene")), 0u);
    EXPECT_FALSE(fs::exists(bakes[kMaxKeptBakes - 2]));
    EXPECT_TRUE(fs::exists(bakes[kMaxKeptBakes - 1]));
}

TEST_F(CookedLeftoversTest, ABakeThisBuildCannotUseTakesNoPlaceAndGoes)
{
    const fs::path stale = KeepBake("levels/hall.sscene", 1, 0, 1);
    const fs::path empty = CookStateFolder(Root, "levels/hall.sscene") / CookStepIds::DirectLightmap / "0000000000000002";
    fs::create_directories(empty);
    const fs::path usable = KeepBake("levels/hall.sscene", 3, 30);

    (void)DeleteSurplusKeptSteps(CookStateFolder(Root, "levels/hall.sscene"));

    EXPECT_FALSE(fs::exists(stale));
    EXPECT_FALSE(fs::exists(empty));
    EXPECT_TRUE(fs::exists(usable));
}
