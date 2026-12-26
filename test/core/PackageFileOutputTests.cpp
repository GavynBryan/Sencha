#include "../support/MemoryPackage.h"

#include <assets/package/PackageFileOutput.h>
#include <core/io/FileBytes.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <map>

namespace
{
    namespace fs = std::filesystem;

    class PackageFileOutputTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            Root = fs::temp_directory_path()
                / ("sencha_package_" + std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()));
            fs::remove_all(Root);
            fs::create_directories(Root);
        }
        void TearDown() override { fs::remove_all(Root); }

        fs::path First() const { return Root / "game.spak"; }

        void Write(const std::vector<PackagedRun>& runs)
        {
            PackageFileOutput output(First());
            std::string error;
            ASSERT_TRUE(WritePackage({ .Runs = runs }, 1, output, error)) << error;
        }

        // Every file here by name, and gives each a time no write would.
        std::vector<std::string> NamesOnceAged()
        {
            std::vector<std::string> names;
            for (const fs::directory_entry& entry : fs::directory_iterator(Root))
            {
                names.push_back(entry.path().filename().string());
                fs::last_write_time(entry.path(), kAged);
            }
            std::ranges::sort(names);
            return names;
        }

        std::vector<std::string> NamesWritten() const
        {
            std::vector<std::string> names;
            for (const fs::directory_entry& entry : fs::directory_iterator(Root))
                if (entry.last_write_time() != kAged)
                    names.push_back(entry.path().filename().string());
            std::ranges::sort(names);
            return names;
        }

        // What is on the disk is what a build into an empty folder gives.
        void ExpectHolds(const std::vector<PackagedRun>& runs)
        {
            const MemoryPackage fresh = Packaged(runs, 1);
            for (std::uint32_t volume = 0; volume < fresh.Volumes.size(); ++volume)
            {
                std::vector<std::byte> bytes;
                ASSERT_TRUE(ReadFileBytes(PackageVolumeFile(First(), volume), bytes));
                EXPECT_TRUE(bytes == fresh.Volumes[volume]) << volume;
            }
            std::string error;
            EXPECT_NE(PackageReader::OpenFiles(First(), error), nullptr) << error;
        }

        const fs::file_time_type kAged = fs::file_time_type::clock::now() - std::chrono::hours(1000);
        fs::path Root;
    };

    PackagedRun Zone(std::string name, std::uint32_t seed)
    {
        return { AssetOf("asset://" + std::move(name), NoiseBytes(3000, seed)) };
    }

    using Names = std::vector<std::string>;
}

TEST_F(PackageFileOutputTest, WritesOneFileForEachVolume)
{
    Write({ Zone("a", 1), Zone("b", 2), Zone("c", 3) });
    EXPECT_EQ(NamesOnceAged(), (Names{ "game.001.spak", "game.002.spak", "game.spak" }));
    ExpectHolds({ Zone("a", 1), Zone("b", 2), Zone("c", 3) });
}

TEST_F(PackageFileOutputTest, TheSamePackageAgainWritesNoFile)
{
    Write({ Zone("a", 1), Zone("b", 2) });
    NamesOnceAged();
    Write({ Zone("a", 1), Zone("b", 2) });
    EXPECT_EQ(NamesWritten(), Names{});
}

TEST_F(PackageFileOutputTest, AChangedZoneRewritesItsVolumeAndTheFirst)
{
    Write({ Zone("a", 1), Zone("b", 2), Zone("c", 3) });
    NamesOnceAged();
    Write({ Zone("a", 1), Zone("b", 20), Zone("c", 3) });
    EXPECT_EQ(NamesWritten(), (Names{ "game.001.spak", "game.spak" }));
    ExpectHolds({ Zone("a", 1), Zone("b", 20), Zone("c", 3) });
}

TEST_F(PackageFileOutputTest, AVolumeThatGrowsOrShrinksIsRewritten)
{
    const PackagedRun longer{ Zone("b", 2).front(), Zone("c", 3).front() };
    Write({ Zone("a", 1), Zone("b", 2) });
    Write({ Zone("a", 1), longer });
    ExpectHolds({ Zone("a", 1), longer });
    Write({ Zone("a", 1), Zone("b", 2) });
    ExpectHolds({ Zone("a", 1), Zone("b", 2) });
}

TEST_F(PackageFileOutputTest, AFileTheVolumeIsOnlyTheStartOfIsReplaced)
{
    Write({ Zone("a", 1) });
    std::vector<std::byte> bytes;
    ASSERT_TRUE(ReadFileBytes(First(), bytes));
    bytes.resize(bytes.size() + 100);
    ASSERT_TRUE(WriteFileBytes(First(), bytes));
    Write({ Zone("a", 1) });
    ExpectHolds({ Zone("a", 1) });
}

TEST_F(PackageFileOutputTest, VolumesThePackageNoLongerHasAreRemoved)
{
    Write({ Zone("a", 1), Zone("b", 2), Zone("c", 3) });
    Write({ Zone("a", 1) });
    EXPECT_EQ(NamesOnceAged(), Names{ "game.spak" });
    ExpectHolds({ Zone("a", 1) });
}

TEST_F(PackageFileOutputTest, AnOldVolumeThatCannotBeRemovedIsNamedAndFoundTheNextTime)
{
    Write({ Zone("a", 1), Zone("b", 2) });
    fs::create_directories(Root / "game.002.spak" / "held");
    {
        PackageFileOutput output(First());
        std::string error;
        EXPECT_FALSE(WritePackage({ .Runs = { Zone("a", 1) } }, 1, output, error));
        EXPECT_NE(error.find("game.002.spak"), std::string::npos) << error;
    }
    ExpectHolds({ Zone("a", 1) });
    fs::remove(Root / "game.002.spak" / "held");
    Write({ Zone("a", 1) });
    EXPECT_EQ(NamesOnceAged(), Names{ "game.spak" });
}

TEST_F(PackageFileOutputTest, APackageThatFailsChangesNothing)
{
    Write({ Zone("a", 1), Zone("b", 2) });
    NamesOnceAged();
    PackagedRun broken = Zone("d", 4);
    broken.front().Content = nullptr;
    const std::vector<PackagedRun> brokenAtOnce{ broken };
    const std::vector<PackagedRun> brokenLater{ Zone("c", 3), broken };
    for (const std::vector<PackagedRun>& runs : { brokenAtOnce, brokenLater })
    {
        PackageFileOutput output(First());
        std::string error;
        EXPECT_FALSE(WritePackage({ .Runs = runs }, 1, output, error));
    }
    EXPECT_EQ(NamesWritten(), Names{});
    ExpectHolds({ Zone("a", 1), Zone("b", 2) });
}

TEST_F(PackageFileOutputTest, SaysWhichFileCouldNotBeWritten)
{
    Write({ Zone("a", 1) });
    fs::create_directories(Root / "game.001.spak");
    PackageFileOutput output(First());
    std::string error;
    EXPECT_FALSE(WritePackage({ .Runs = { Zone("c", 3), Zone("b", 2) } }, 1, output, error));
    EXPECT_NE(error.find("game.001.spak"), std::string::npos) << error;
    // The first file is put in place last, so the old package still opens.
    ExpectHolds({ Zone("a", 1) });
}

TEST(PackageVolumeFile, NumbersEveryVolumeButTheFirst)
{
    EXPECT_EQ(PackageVolumeFile("games/my.game.spak", 0), fs::path("games/my.game.spak"));
    EXPECT_EQ(PackageVolumeFile("games/my.game.spak", 1), fs::path("games/my.game.001.spak"));
    EXPECT_EQ(PackageVolumeFile("game.spak", 1000), fs::path("game.1000.spak"));
}
