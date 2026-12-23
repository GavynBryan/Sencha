#include <core/io/FileLock.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <utility>

namespace
{
class FileLockTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        File = std::filesystem::temp_directory_path()
            / ("sencha_lock_" + std::string(testing::UnitTest::GetInstance()->current_test_info()->name()));
        std::filesystem::remove(File);
    }
    void TearDown() override
    {
        std::error_code ec;
        std::filesystem::remove(File, ec);
    }

    std::filesystem::path File;
};
} // namespace

TEST_F(FileLockTest, ManyShareItAndNoneThenHasItAlone)
{
    std::optional<FileLock> first = FileLock::Share(File);
    std::optional<FileLock> second = FileLock::Share(File);
    ASSERT_TRUE(first && second);
    EXPECT_FALSE(FileLock::TryExclusive(File));
    first.reset();
    EXPECT_FALSE(FileLock::TryExclusive(File));
    second.reset();
    EXPECT_TRUE(FileLock::TryExclusive(File));
}

TEST_F(FileLockTest, OneHasItAloneUntilItGoes)
{
    std::optional<FileLock> alone = FileLock::TryExclusive(File);
    ASSERT_TRUE(alone);
    EXPECT_FALSE(FileLock::TryExclusive(File));
    FileLock moved = std::move(*alone);
    alone.reset();
    EXPECT_FALSE(FileLock::TryExclusive(File)) << "the one moved to holds it";
    {
        const FileLock last = std::move(moved);
    }
    EXPECT_TRUE(FileLock::Share(File));
}

TEST_F(FileLockTest, AFolderThatIsNotThereHasNoLock)
{
    EXPECT_FALSE(FileLock::Share(File / "none" / ".lock"));
    EXPECT_FALSE(FileLock::TryExclusive(File / "none" / ".lock"));
}
