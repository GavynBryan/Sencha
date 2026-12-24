#include <assets/cook/ContentManifestCook.h>
#include <core/assets/ContentFolder.h>
#include <core/io/FileBytes.h>
#include <core/logging/LoggingProvider.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <vector>

// A build without the cook mounts these as they are committed.
class ShippedContentManifest : public testing::TestWithParam<const char*>
{
};

TEST_P(ShippedContentManifest, ListsWhatTheFolderHolds)
{
    const std::filesystem::path root = std::filesystem::path(SENCHA_REPO_ROOT) / GetParam();
    std::vector<std::byte> committed;
    ASSERT_TRUE(ReadFileBytes(root / kCookedCacheDirName / kContentManifestFileName, committed));

    LoggingProvider logging;
    const auto listed = ListContent(root, logging.GetLogger<ShippedContentManifest>());
    ASSERT_TRUE(listed.has_value());
    EXPECT_FALSE(listed->empty());
    EXPECT_EQ(EncodeContentManifest(*listed), committed)
        << "cook it again: ctest --test-dir build -R '^Cook(Engine|EditorUi)Content$'";
}

INSTANTIATE_TEST_SUITE_P(Roots, ShippedContentManifest, testing::Values("engine/assets", "editor/ui"));
