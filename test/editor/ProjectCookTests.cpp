#include "cook/CookReceipt.h"
#include "cook/CookStepCache.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "project/Project.h"
#include "project/ProjectCook.h"

#include <core/logging/LoggingProvider.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <sstream>
#include <string>

namespace
{
    namespace fs = std::filesystem;

    class ProjectCookTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { RegisterDocumentSerializers(); }

        void SetUp() override
        {
            fs::create_directories(Assets() / "levels");
            Project.Directory = Root.string();
            Project.ContentRoots = { Assets().string() };
            EditorDocument hall(Logging);
            hall.SetContentRoots({ Assets() });
            (void)hall.GetScene().CreateEntity(Vec3d{ 0, 1, 0 });
            ASSERT_TRUE(hall.SaveAs((Assets() / "levels/hall.sscene").generic_string()));
        }
        void TearDown() override
        {
            std::error_code ec;
            fs::remove_all(Root, ec);
        }

        [[nodiscard]] fs::path Assets() const { return Root / "assets"; }

        const fs::path Root = fs::temp_directory_path()
            / ("sencha_project_cook_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        LoggingProvider Logging;
        ProjectDescriptor Project;
        std::ostringstream Said;
    };
}

TEST_F(ProjectCookTest, AProfileTheProjectDoesNotHaveCooksNothingAndSaysSo)
{
    EXPECT_EQ(CookProject(Project, {}, "for_release", Logging, Said), ProjectCookResult::CouldNotStart);
    EXPECT_NE(Said.str().find("for_release"), std::string::npos) << Said.str();
    EXPECT_FALSE(fs::exists(Assets() / ".cooked/levels/hall.smap"));
}

TEST_F(ProjectCookTest, EveryLevelCooksWithTheProfileAskedFor)
{
    CookProfile release = BuiltInCookProfiles().front();
    release.Id = "for_release";
    Project.CookProfiles = { release };
    ASSERT_EQ(CookProject(Project, {}, "for_release", Logging, Said), ProjectCookResult::Cooked) << Said.str();

    DocumentCookReceipt receipt;
    ASSERT_TRUE(LoadDocumentCookReceipt(DocumentCookReceiptPath(Assets(), "levels/hall.sscene", "levels/hall"), receipt));
    EXPECT_EQ(receipt.PublishedProfileId, "for_release");
}
