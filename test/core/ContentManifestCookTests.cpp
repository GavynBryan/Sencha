#ifdef SENCHA_ENABLE_COOK

#include <assets/cook/ContentManifestCook.h>
#include <assets/cook/CookedCache.h>
#include <core/assets/ContentFolder.h>
#include <core/assets/ContentManifest.h>
#include <core/io/FileBytes.h>
#include <core/logging/LoggingProvider.h>
#include "../support/CapturedLog.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

namespace
{
    namespace fs = std::filesystem;

    struct ContentManifestCook : testing::Test
    {
        ContentManifestCook()
            : Log(Logging.AddSink<CapturedLog>())
        {
        }
        ~ContentManifestCook() override
        {
            std::error_code ec;
            fs::permissions(Root / "closed", fs::perms::owner_all, ec);
            fs::remove_all(Root, ec);
        }

        void Write(const std::string& file, std::string_view text) const
        {
            ASSERT_TRUE(WriteFileTextMakingFolders(Root / file, text));
        }
        [[nodiscard]] std::vector<ContentManifestEntry> List()
        {
            return ListContent(Root, Logging.GetLogger<ContentManifestCook>()).value_or(std::vector<ContentManifestEntry>{});
        }
        [[nodiscard]] bool Refresh() { return RefreshContentManifest(Root, Logging.GetLogger<ContentManifestCook>()); }
        [[nodiscard]] fs::path Manifest() const { return Root / kCookedCacheDirName / kContentManifestFileName; }

        [[nodiscard]] static std::vector<std::string> Blobs(const std::vector<ContentManifestEntry>& entries)
        {
            std::vector<std::string> blobs;
            for (const ContentManifestEntry& entry : entries)
                blobs.push_back(entry.Path + " <- " + entry.Blob);
            return blobs;
        }

        fs::path Root = fs::temp_directory_path() / ("sencha_manifest_cook_" + std::to_string(std::random_device{}()));
        LoggingProvider Logging;
        CapturedLog& Log;
    };
}

TEST_F(ContentManifestCook, ListsEachAssetOnceUnderTheNameAGameAsksFor)
{
    Write("effects/burn.sdata", R"({"type": "effect.definition", "version": 1})");
    Write("levels/yard.sscene", "{}");
    Write("sounds/tone.wav", "a source, which no game reads");
    Write(".cooked/sounds/tone.wav.sclip", "");
    Write(".cooked/levels/yard.smap", "");
    Write(".cooked/worlds/town.swmap", "");
    Write(".cooked/.staging/half.smap", "");
    Write(".trash/1/old.sdata", "{}");
    CookedCacheIndex index;
    index.Put({ .SourceRelPath = "sounds/tone.wav", .InputFingerprint = 1,
                .Artifacts = { { "asset://sounds/tone.wav", ".cooked/sounds/tone.wav.sclip", AssetType::Audio, 1 } } });
    index.Put({ .SourceRelPath = "levels/yard.sscene", .InputFingerprint = 1,
                .Artifacts = { { "asset://levels/yard.smap", ".cooked/levels/yard.smap", AssetType::Scene, 1 },
                               { "asset://levels/yard.scol", ".cooked/levels/yard.scol", AssetType::Collision, 1 } } });
    ASSERT_TRUE(index.SaveToFile((Root / ".cooked/index.json").generic_string()));

    EXPECT_EQ(Blobs(List()), (std::vector<std::string>{
        "asset://effects/burn.sdata <- effects/burn.sdata",
        "asset://levels/yard.smap <- .cooked/levels/yard.smap",
        "asset://sounds/tone.wav <- .cooked/sounds/tone.wav.sclip",
        "asset://worlds/town.swmap <- .cooked/worlds/town.swmap",
    })) << "the index names a collision that is not there, and hidden folders hold no content";
}

TEST_F(ContentManifestCook, WritesTheFileOnlyWhenTheContentChanged)
{
    Write("effects/burn.sdata", R"({"type": "effect.definition", "version": 1})");
    ASSERT_TRUE(Refresh());
    const fs::file_time_type old = fs::last_write_time(Manifest()) - std::chrono::hours(1);
    fs::last_write_time(Manifest(), old);
    ASSERT_TRUE(Refresh());
    EXPECT_EQ(fs::last_write_time(Manifest()), old);

    Write("effects/burn.sdata", R"({"type": "effect.definition", "version": 1, "abstract": true})");
    ASSERT_TRUE(Refresh());
    EXPECT_GT(fs::last_write_time(Manifest()), old);
}

// Read as an empty index, it would list each cooked file under the cook's own name for it.
TEST_F(ContentManifestCook, AnIndexItCannotReadKeepsTheLastManifest)
{
    Write(".cooked/tone.wav.sclip", "");
    CookedCacheIndex index;
    index.Put({ .SourceRelPath = "tone.wav", .InputFingerprint = 1,
                .Artifacts = { { "asset://tone.wav", ".cooked/tone.wav.sclip", AssetType::Audio, 1 } } });
    ASSERT_TRUE(index.SaveToFile((Root / ".cooked/index.json").generic_string()));
    ASSERT_TRUE(Refresh());
    std::vector<std::byte> before;
    ASSERT_TRUE(ReadFileBytes(Manifest(), before));

    Write(".cooked/index.json", R"({"version": 1, "sources": []})");
    EXPECT_FALSE(Refresh());
    std::vector<std::byte> after;
    ASSERT_TRUE(ReadFileBytes(Manifest(), after));
    EXPECT_EQ(after, before);
    EXPECT_EQ(Log.Errors().size(), 1u);
}

// A folder that cannot be read would otherwise be a game with assets missing.
TEST_F(ContentManifestCook, AFolderItCannotListKeepsTheLastManifest)
{
    Write("effects/burn.sdata", R"({"type": "effect.definition", "version": 1})");
    Write("closed/ember.sdata", R"({"type": "effect.definition", "version": 1})");
    ASSERT_TRUE(Refresh());
    fs::permissions(Root / "closed", fs::perms::none);
    std::error_code closed;
    if (fs::directory_iterator(Root / "closed", closed); !closed)
        GTEST_SKIP() << "this user reads every folder";

    std::vector<std::byte> before;
    std::vector<std::byte> after;
    ASSERT_TRUE(ReadFileBytes(Manifest(), before));
    EXPECT_FALSE(Refresh());
    ASSERT_TRUE(ReadFileBytes(Manifest(), after));
    EXPECT_EQ(after, before);
    EXPECT_EQ(Log.Errors().size(), 1u);
}

#endif // SENCHA_ENABLE_COOK
