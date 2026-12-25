#include "cook/CookArtifactTransaction.h"
#include "cook/CookReceipt.h"
#include "cook/CookStepProgress.h"
#include "cook/DocumentArtifactCatalog.h"
#include "cook/DocumentCook.h"
#include "cook/DocumentCookContext.h"
#include "cook/DocumentCookOutput.h"

#include <core/logging/LoggingProvider.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace
{
    namespace fs = std::filesystem;

    class DocumentCookOutputTest : public ::testing::Test
    {
    protected:
        void SetUp() override { fs::create_directories(Root); }
        void TearDown() override
        {
            std::error_code ec;
            fs::remove_all(Root, ec);
        }

        const fs::path Root = fs::temp_directory_path()
            / ("sencha_cook_output_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        const DocumentCookPaths Paths = DeriveDocumentCookPaths(Root, "levels/hall.sscene", "hall", {}, 0);
        const std::vector<std::byte> Bytes{ std::byte{ 1 }, std::byte{ 2 } };
        CookArtifactTransaction Transaction{ Root, "levels/hall" };
        DocumentArtifactCatalog Catalog;
        CookStepProgress Progress{ nullptr, {} };
        LoggingProvider Logging;
        DocumentCookResult Result;
        const DocumentCookContext Context{ Root, Paths, Transaction, Catalog, Progress, Logging, Result };
    };
}

TEST_F(DocumentCookOutputTest, AnArtifactIsInPlaceOnlyOnceTheCookCommits)
{
    const std::optional<CookedArtifact> staged = StageArtifact(Context, AssetType::StaticMesh, "cell.smesh", Bytes);
    ASSERT_TRUE(staged.has_value()) << Result.Error;
    EXPECT_EQ(staged->Path, "asset://levels/hall/cell.smesh");
    EXPECT_EQ(staged->FileRelPath, ".cooked/levels/hall/cell.smesh");
    EXPECT_FALSE(fs::exists(Root / staged->FileRelPath));
    ASSERT_TRUE(Transaction.Commit());
    EXPECT_EQ(fs::file_size(Root / staged->FileRelPath), Bytes.size());
}

TEST_F(DocumentCookOutputTest, ACookerThatMadeNothingFailsTheCookByTheFilesName)
{
    EXPECT_FALSE(StageArtifact(Context, AssetType::StaticMesh, "cell.smesh", {}).has_value());
    EXPECT_NE(Result.Error.find("cell.smesh"), std::string::npos) << Result.Error;
}

TEST_F(DocumentCookOutputTest, AKeptFileThatIsGoneFailsTheCook)
{
    CookStepReceipt kept{ .StepId = "lightmaps" };
    kept.Artifacts.push_back({ "asset://kept/lightmap.stex", ".cooked/kept/lightmap.stex", AssetType::Texture });
    EXPECT_FALSE(RestoreKeptStep(Context, kept).has_value());
    EXPECT_FALSE(Result.Error.empty());
}

TEST_F(DocumentCookOutputTest, AKeptStepOfNoFilesFailsTheCookByTheStepsName)
{
    EXPECT_FALSE(RestoreKeptStep(Context, { .StepId = "lightmaps" }).has_value());
    EXPECT_NE(Result.Error.find("lightmaps"), std::string::npos) << Result.Error;
}
