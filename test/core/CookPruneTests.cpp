#include <assets/cook/CookPrune.h>
#include <assets/cook/CookedCache.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    namespace fs = std::filesystem;

    class CookPruneTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            Root = fs::temp_directory_path()
                / ("sencha_prune_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
            fs::remove_all(Root);
            fs::create_directories(Root);
        }
        void TearDown() override { std::error_code ec; fs::remove_all(Root, ec); }

        void Touch(const std::string& relPath)
        {
            const fs::path p = Root / relPath;
            fs::create_directories(p.parent_path());
            std::ofstream(p, std::ios::trunc) << "x";
        }

        // Registers a source with one Generated artifact, both backed by files.
        void AddSource(const std::string& sourceRel, const std::string& artifactRel, const std::string& target = {})
        {
            Touch(sourceRel);
            Touch(artifactRel);
            CookedSourceEntry entry;
            entry.SourceRelPath = sourceRel;
            entry.Target = target;
            entry.InputFingerprint = 1;
            entry.Artifacts.push_back(CookedArtifact{
                "asset://" + artifactRel, artifactRel, AssetType::StaticMesh });
            Index.Put(std::move(entry));
        }

        std::size_t Prune()
        {
            const std::vector<CookedSourceEntry> dropped = DropGoneSources(Index, { &Root, 1 });
            DeleteDroppedArtifacts(dropped, Index, Root);
            return dropped.size();
        }

        fs::path Root;
        CookedCacheIndex Index;
    };
}

TEST_F(CookPruneTest, OnlyAGoneSourceLosesItsEntryAndItsFiles)
{
    AddSource("levels/a.json", ".cooked/levels/a/m.smesh");
    AddSource("levels/b.json", ".cooked/levels/b/m.smesh");
    AddSource("levels/c.json", ".cooked/levels/c/m.smesh");
    fs::remove(Root / "levels/b.json");

    EXPECT_EQ(Prune(), 1u);
    EXPECT_NE(Index.Find("levels/a.json"), nullptr);
    EXPECT_EQ(Index.Find("levels/b.json"), nullptr);
    EXPECT_NE(Index.Find("levels/c.json"), nullptr);
    EXPECT_TRUE(fs::exists(Root / ".cooked/levels/a/m.smesh"));
    EXPECT_FALSE(fs::exists(Root / ".cooked/levels/b/m.smesh"));
    EXPECT_TRUE(fs::exists(Root / ".cooked/levels/c/m.smesh"));
}

TEST_F(CookPruneTest, ASourceIsGoneOnlyWhenEveryRootSaysSo)
{
    Touch("assets/levels/here.sscene");
    Touch("shared/levels/there.sscene");
    const fs::path roots[] = { Root / "assets", Root / "shared" };
    EXPECT_FALSE(IsSourceGone(roots, "levels/here.sscene"));
    EXPECT_FALSE(IsSourceGone(roots, "levels/there.sscene"));
    EXPECT_TRUE(IsSourceGone(roots, "levels/nowhere.sscene"));

    const fs::path withOneAway[] = { Root / "assets", Root / "unplugged" };
    EXPECT_FALSE(IsSourceGone(withOneAway, "levels/nowhere.sscene"));
    EXPECT_FALSE(IsSourceGone({}, "levels/nowhere.sscene"));
}

TEST_F(CookPruneTest, AGoneSourceLeavesItsZoneToTheWorldThatLoadsIt)
{
    const std::string zone = ".cooked/levels/_world-generations/w/1/00ff.smap";
    AddSource("levels/old.json", ".cooked/levels/old.smap", "levels/old");
    AddSource("levels/old.json", zone, "levels/_world-generations/w/1");
    fs::remove(Root / "levels/old.json");

    EXPECT_EQ(Prune(), 2u);
    EXPECT_EQ(Index.Size(), 0u);
    EXPECT_FALSE(fs::exists(Root / ".cooked/levels/old.smap"));
    EXPECT_TRUE(fs::exists(Root / zone));
}

TEST_F(CookPruneTest, AFileAnotherSourceStillNamesStays)
{
    AddSource("textures/a.png", ".cooked/textures/shared.stex");
    AddSource("textures/b.png", ".cooked/textures/shared.stex");
    fs::remove(Root / "textures/a.png");

    EXPECT_EQ(Prune(), 1u);
    EXPECT_TRUE(fs::exists(Root / ".cooked/textures/shared.stex"));
}

TEST_F(CookPruneTest, AFileNoEntryNamesStays)
{
    AddSource("levels/old.json", ".cooked/levels/old.smap");
    Touch(".cooked/levels/old.smap.2026-10-18.bak");
    fs::remove(Root / "levels/old.json");

    EXPECT_EQ(Prune(), 1u);
    EXPECT_TRUE(fs::exists(Root / ".cooked/levels/old.smap.2026-10-18.bak"));
}

TEST_F(CookPruneTest, AnEntryNamingAuthoredContentDeletesNoneOfIt)
{
    AddSource("levels/old.json", "textures/brick.png");
    AddSource("levels/older.json", ".cooked/../textures/stone.png");
    fs::remove(Root / "levels/old.json");
    fs::remove(Root / "levels/older.json");

    EXPECT_EQ(Prune(), 2u);
    EXPECT_TRUE(fs::exists(Root / "textures/brick.png"));
    EXPECT_TRUE(fs::exists(Root / "textures/stone.png"));
}

TEST(CookedCachePaths, AWorldGenerationIsToldFromAFolderNamedLikeOne)
{
    EXPECT_TRUE(IsInWorldGeneration(".cooked/levels/_world-generations/w/1/00ff.smap"));
    EXPECT_TRUE(IsInWorldGeneration("_world-generations/w/1"));
    EXPECT_FALSE(IsInWorldGeneration("levels/old_world-generations/1"));
    EXPECT_FALSE(IsInWorldGeneration("levels/hall"));
}
