#include "../support/ReadBytes.h"
#include "cook/CookedLeftovers.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/DocumentSerialization.h"
#include "cook/PublishedCook.h"
#include "cook/WorldCook.h"
#include "document/WorldDocument.h"

#include <assets/cook/CookedCache.h>
#include <core/io/FileBytes.h>
#include <core/json/JsonStringify.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <zone/WorldPartitionManifest.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <set>
#include <string>
#include <vector>

namespace
{
namespace fs = std::filesystem;

// A world of two zones, cooked once.
class WorldLeftoversTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        Folder = fs::temp_directory_path()
            / ("sencha_world_leftovers_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        fs::remove_all(Folder);
        Root = Folder / "assets";
        fs::create_directories(Root / "materials/dev");
        ASSERT_TRUE(WriteFileText(Root / "materials/dev/gray.smat", "{}"));

        World.NewWorld("Town");
        World.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
        Second = World.AddZone(World.Manifest().Graphs[0].Id, "Second");
        ASSERT_TRUE(World.SetZoneBounds(Second, Aabb3d::FromMinMax(Vec3d{ 24, 0, -5 }, Vec3d{ 40, 4, 5 })));
        ASSERT_TRUE(World.SetFocusZone(Second));
        World.FocusDocument().GetScene().CreateBrush(Vec3d{ 32, 0, 0 });
        ASSERT_TRUE(World.SaveWorldAs((Root / "town.sworld").string()));
        Cook();
    }

    void TearDown() override
    {
        std::error_code ec;
        fs::remove_all(Folder, ec);
    }

    void Cook() { Cook(World); }

    void Cook(WorldDocument& world)
    {
        const WorldCookResult cooked = CookWorld(world, Root, Logging, nullptr);
        ASSERT_TRUE(cooked.Success) << cooked.Error;
    }

    void ChangeTheSecondZoneAndCook()
    {
        World.FocusDocument().GetScene().CreateBrush(Vec3d{ 36, 0, 0 });
        World.FocusDocument().MarkDirty(); // as an editor command does
        ASSERT_TRUE(World.SaveWorld());
        Cook();
    }

    [[nodiscard]] fs::path SecondZonesScene() { return WorldCookScenePath(Root, "town", Second, Logging); }

    // Everything any cook published for the zones of any world, by its path in the cooked folder.
    [[nodiscard]] std::set<std::string> ZoneCopies() const
    {
        std::set<std::string> copies;
        for (const fs::directory_entry& entry : fs::recursive_directory_iterator(Root / ".cooked"))
            if (entry.is_regular_file() && IsInWorldGeneration(entry.path().generic_string()))
                copies.insert(entry.path().lexically_relative(Root / ".cooked").generic_string());
        return copies;
    }

    [[nodiscard]] CookedCacheIndex Index() const
    {
        CookedCacheIndex index;
        EXPECT_TRUE(CookedCacheIndex::LoadFromFile((Root / ".cooked/index.json").generic_string(), index));
        return index;
    }

    void Open(std::vector<fs::path> otherRoots = {})
    {
        otherRoots.push_back(Root);
        (void)ClearAndHoldCookedFolders(otherRoots, Logging.GetLogger<WorldLeftoversTest>());
    }

    LoggingProvider Logging;
    WorldDocument World{ Logging };
    ZoneId Second{};
    fs::path Folder;
    fs::path Root;
};
} // namespace

TEST_F(WorldLeftoversTest, OpeningAProjectClearsTheCopiesOfAZoneCookedAgainSince)
{
    const std::set<std::string> first = ZoneCopies();
    const fs::path before = SecondZonesScene();
    ChangeTheSecondZoneAndCook();
    const std::set<std::string> both = ZoneCopies();
    ASSERT_NE(SecondZonesScene(), before);
    ASSERT_TRUE(std::ranges::includes(both, first));

    Open();

    EXPECT_FALSE(fs::exists(before));
    const std::set<std::string> left = ZoneCopies();
    EXPECT_LT(left.size(), both.size());
    std::size_t recorded = 0;
    const CookedCacheIndex index = Index();
    for (const auto& [key, entry] : index.Entries())
        for (const CookedArtifact& artifact : entry.Artifacts)
        {
            EXPECT_TRUE(fs::exists(Root / artifact.FileRelPath)) << artifact.FileRelPath;
            recorded += IsInWorldGeneration(artifact.FileRelPath) ? 1 : 0;
        }
    EXPECT_EQ(left.size(), recorded) << "what the last cook published, and no more";

    Cook();
    EXPECT_EQ(ZoneCopies(), left) << "nothing the world needs was missing";
}

TEST_F(WorldLeftoversTest, AWorldCookedOnceKeepsEverything)
{
    const std::set<std::string> cooked = ZoneCopies();
    const std::vector<std::byte> index = ReadBytes(Root / ".cooked/index.json");
    ASSERT_FALSE(cooked.empty());

    Open();

    EXPECT_EQ(ZoneCopies(), cooked);
    EXPECT_EQ(ReadBytes(Root / ".cooked/index.json"), index);
}

TEST_F(WorldLeftoversTest, AZoneTakenOutOfTheWorldGoesOnceTheWorldIsCookedWithoutIt)
{
    WorldPartitionManifest smaller = World.Manifest();
    std::erase_if(smaller.Zones, [this](const ZoneHeader& zone) { return zone.Id == Second; });
    ASSERT_TRUE(WriteFileText(Root / "town.sworld", JsonStringify(WriteWorldPartitionManifest(smaller), true)));
    Open();
    EXPECT_TRUE(fs::exists(SecondZonesScene())) << "the cooked world still loads it";
    WorldDocument without(Logging);
    ASSERT_TRUE(without.LoadWorld((Root / "town.sworld").string()));
    Cook(without);

    Open();

    for (const std::string& copy : ZoneCopies())
        EXPECT_EQ(copy.find(ZoneIdToString(Second)), std::string::npos) << copy;
    const CookedCacheIndex index = Index();
    for (const auto& [key, entry] : index.Entries())
        EXPECT_EQ(key.Target.find(ZoneIdToString(Second)), std::string::npos) << key.Target;
}

TEST_F(WorldLeftoversTest, AWorldThatCannotBeReadKeepsAllItsCopies)
{
    const std::size_t once = ZoneCopies().size();
    ChangeTheSecondZoneAndCook();
    const std::set<std::string> both = ZoneCopies();
    ASSERT_GT(both.size(), once);

    const fs::path scene = SecondZonesScene();
    const std::vector<std::byte> sceneBytes = ReadBytes(scene);
    ASSERT_TRUE(WriteFileText(scene, "not a scene"));
    Open();
    EXPECT_EQ(ZoneCopies(), both);

    ASSERT_TRUE(WriteFileBytes(scene, sceneBytes));
    ASSERT_TRUE(WriteFileText(CookedWorldPath(Root, "town"), "not a world"));
    Open();
    EXPECT_EQ(ZoneCopies(), both);
}

TEST_F(WorldLeftoversTest, AWorldNoContentRootHoldsLosesAllItPublished)
{
    const fs::path elsewhere = Folder / "shared";
    fs::create_directories(elsewhere);
    fs::rename(Root / "town.sworld", elsewhere / "town.sworld");
    const std::set<std::string> cooked = ZoneCopies();
    Open({ elsewhere });
    EXPECT_EQ(ZoneCopies(), cooked) << "another content root holds it";

    fs::rename(elsewhere, Folder / "away");
    Open({ elsewhere });
    EXPECT_EQ(ZoneCopies(), cooked) << "the root that may hold it cannot be asked";

    fs::rename(Folder / "away", elsewhere);
    fs::remove(elsewhere / "town.sworld");
    Open({ elsewhere });

    EXPECT_TRUE(ZoneCopies().empty());
    EXPECT_FALSE(fs::exists(CookedWorldPath(Root, "town")));
    const CookedCacheIndex index = Index();
    for (const auto& [key, entry] : index.Entries())
        EXPECT_FALSE(IsInWorldGeneration(key.Target)) << key.Target;
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(Root / ".cooked"))
        EXPECT_NE(entry.path().filename().string(), kWorldGenerationsFolder) << "an empty folder is left";
}

TEST_F(WorldLeftoversTest, ACookedFolderWithNoSourceBesideItIsLeftAsItIs)
{
    ChangeTheSecondZoneAndCook();
    const std::set<std::string> both = ZoneCopies();
    std::vector<fs::path> sources;
    for (const fs::directory_entry& entry : fs::directory_iterator(Root))
        if (entry.path().filename() != ".cooked")
            sources.push_back(entry.path());
    for (const fs::path& source : sources)
        fs::remove_all(source);

    Open();

    EXPECT_EQ(ZoneCopies(), both);
    EXPECT_TRUE(fs::exists(CookedWorldPath(Root, "town")));
}

TEST_F(WorldLeftoversTest, AWorldInAFolderThatIsALinkOrCannotBeReadIsStillThere)
{
    const fs::path linked = Folder / "linked";
    fs::create_directories(linked);
    fs::create_directory_symlink(linked, Root / "maps");
    for (const char* moved : { "town.sworld", "levels" })
        fs::rename(Root / moved, linked / moved);
    WorldDocument moved(Logging);
    ASSERT_TRUE(moved.LoadWorld((Root / "maps/town.sworld").string()));
    Cook(moved);

    Open();
    const std::set<std::string> cooked = ZoneCopies();
    EXPECT_TRUE(fs::exists(SecondZonesScene())) << "it was cooked again where it is now";

    fs::permissions(linked, fs::perms::none);
    Open();
    fs::permissions(linked, fs::perms::owner_all);
    EXPECT_EQ(ZoneCopies(), cooked);
    EXPECT_TRUE(fs::exists(CookedWorldPath(Root, "town")));

    fs::remove(linked / "town.sworld");
    Open();
    EXPECT_FALSE(fs::exists(CookedWorldPath(Root, "town")));
}

// Both publish worlds/town.swmap, and the one cooked last is what it holds.
TEST_F(WorldLeftoversTest, OfTwoWorldsWithOneNameTheFileIsTheOneCookedLast)
{
    const fs::path other = Root / "other";
    fs::create_directories(other);
    for (const char* copied : { "town.sworld", "levels" })
        fs::copy(Root / copied, other / copied, fs::copy_options::recursive);
    WorldDocument second(Logging);
    ASSERT_TRUE(second.LoadWorld((other / "town.sworld").string()));
    Cook(second);

    fs::remove(other / "town.sworld");
    Open();
    EXPECT_FALSE(fs::exists(CookedWorldPath(Root, "town"))) << "it was the other's, though the first is still there";

    fs::copy(Root / "town.sworld", other / "town.sworld");
    Cook(second);
    fs::remove(Root / "town.sworld");
    Open();
    EXPECT_TRUE(fs::exists(CookedWorldPath(Root, "town")));
}

TEST_F(WorldLeftoversTest, AWorldFileNoCookMadeHereGoes)
{
    const fs::path byHand = CookedWorldPath(Root, "shipped_by_hand");
    fs::copy_file(CookedWorldPath(Root, "town"), byHand);
    Open();
    EXPECT_FALSE(fs::exists(byHand));
    EXPECT_TRUE(fs::exists(CookedWorldPath(Root, "town")));
}

// Where Town and town are one folder, a renamed world loads its zones by the new name from the folder of the old one.
TEST_F(WorldLeftoversTest, AFileTheWorldLoadsByAnotherSpellingIsNotACopy)
{
    const fs::path generations = Root / ".cooked/levels" / kWorldGenerationsFolder;
    ASSERT_TRUE(fs::is_directory(generations / "town"));
    fs::rename(generations / "town", generations / "TOWN");
    fs::create_directory_symlink("TOWN", generations / "town");
    fs::create_symlink("town.swmap", CookedWorldPath(Root, "TOWN"));
    const auto files = [&] { return std::distance(fs::recursive_directory_iterator(generations / "TOWN"), {}); };
    const auto before = files();
    ASSERT_GT(before, 0);
    Open();
    EXPECT_EQ(files(), before);
}
