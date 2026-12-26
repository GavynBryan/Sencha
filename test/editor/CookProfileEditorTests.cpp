#include "cook/CookGraph.h"
#include "cook/CookProfile.h"
#include "project/Project.h"
#include "project/CookProfileEditor.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <random>
#include <string>

// The project's cook profiles, edited as properties: built-ins are inherited
// and never written, a duplicate is how one is changed, and nothing reaches the
// project file until Save.
namespace
{
class CookProfileEditorTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        Dir = std::filesystem::temp_directory_path() / ("sencha_cook_profile_editor_" + std::to_string(std::random_device{}()));
        std::filesystem::create_directories(Dir);
        Project.Directory = Dir.generic_string();
        CookProfile nightly;
        nightly.Id = "nightly";
        nightly.Name = "Nightly";
        nightly.TargetSteps = { std::string(CookStepIds::RenderMeshes) };
        Project.CookProfiles.push_back(std::move(nightly));
    }

    void TearDown() override
    {
        std::error_code ec;
        std::filesystem::remove_all(Dir, ec);
    }

    [[nodiscard]] std::size_t IndexOf(std::string_view id) const
    {
        const std::vector<CookProfile> profiles = Editor.Profiles();
        return static_cast<std::size_t>(std::ranges::find(profiles, id, &CookProfile::Id) - profiles.begin());
    }

    PropertyEditResult Commit(std::string_view key, std::string_view value)
    {
        if (!Editor.BeginEdit(key))
            return PropertyEditResult::Refused;
        return Editor.CommitEdit(key, value);
    }

    std::filesystem::path Dir;
    ProjectDescriptor Project;
    CookProfileEditor Editor{ Project };
};
} // namespace

TEST_F(CookProfileEditorTest, ABuiltInReadsAsPropertiesNoneOfWhichCanBeWritten)
{
    Editor.Select(IndexOf("full"));
    ASSERT_TRUE(Editor.SelectedIsBuiltIn());
    for (const PropertyNode& node : Editor.Nodes())
        EXPECT_EQ(node.Descriptor.ReadOnly, node.Key != "default") << node.Key;
    EXPECT_EQ(Commit("name", "Mine"), PropertyEditResult::Refused);
    EXPECT_EQ(Commit("bake.cellSize", "8"), PropertyEditResult::Refused);
    EXPECT_FALSE(Editor.Delete());
    EXPECT_FALSE(Editor.Changed());
}

TEST_F(CookProfileEditorTest, EditingAnOwnedProfileChangesTheProjectButNotTheFile)
{
    Editor.Select(IndexOf("nightly"));
    EXPECT_EQ(Commit("name", "Nightly Build"), PropertyEditResult::Applied);
    EXPECT_EQ(Commit("step.collision", "true"), PropertyEditResult::Applied);
    EXPECT_EQ(Commit("output.structure", "Withdraw"), PropertyEditResult::Applied);
    EXPECT_EQ(Commit("output.structure", "Sometimes"), PropertyEditResult::Refused);

    const CookProfile& owned = Project.CookProfiles.front();
    EXPECT_EQ(owned.Name, "Nightly Build");
    EXPECT_NE(std::ranges::find(owned.TargetSteps, CookStepIds::Collision), owned.TargetSteps.end());
    ASSERT_EQ(owned.OutputPolicies.size(), 1u);
    EXPECT_EQ(owned.OutputPolicies.front().Disposition, CookOutputDisposition::Withdraw);
    EXPECT_TRUE(Editor.Changed());
    EXPECT_FALSE(std::filesystem::exists(Dir / "project.senchaproj"));
}

TEST_F(CookProfileEditorTest, AProfileCanAskForNavigationAndAcoustics)
{
    Editor.Select(IndexOf("nightly"));
    for (const std::string_view id : { CookStepIds::Navigation, CookStepIds::Acoustics })
    {
        SCOPED_TRACE(id);
        EXPECT_EQ(Commit("step." + std::string(id), "true"), PropertyEditResult::Applied);
        EXPECT_EQ(Commit("output." + std::string(id), "Withdraw"), PropertyEditResult::Applied);
        const CookProfile& owned = Project.CookProfiles.front();
        EXPECT_NE(std::ranges::find(owned.TargetSteps, id), owned.TargetSteps.end());
        EXPECT_EQ(CookProfileOutputDisposition(owned, id), CookOutputDisposition::Withdraw);
    }
}

TEST_F(CookProfileEditorTest, CancellingAnEditPutsBackWhatItBeganFrom)
{
    Editor.Select(IndexOf("nightly"));
    ASSERT_TRUE(Editor.BeginEdit("name"));
    EXPECT_EQ(Editor.PreviewEdit("name", "Half Typed"), PropertyEditResult::Applied);
    Editor.CancelEdit("name");
    EXPECT_EQ(Project.CookProfiles.front().Name, "Nightly");
}

TEST_F(CookProfileEditorTest, DuplicatingABuiltInMakesAnOwnedCopyWithItsOwnId)
{
    Editor.Select(IndexOf("full"));
    Editor.Duplicate();
    Editor.Select(IndexOf("full"));
    Editor.Duplicate();
    ASSERT_EQ(Project.CookProfiles.size(), 3u);
    EXPECT_NE(Project.CookProfiles[1].Id, Project.CookProfiles[2].Id);
    EXPECT_FALSE(Project.CookProfiles[2].BuiltIn);
    EXPECT_EQ(Editor.Profiles()[Editor.Selected()].Id, Project.CookProfiles[2].Id) << "the copy is selected";
    EXPECT_EQ(Commit("name", "Tweaked"), PropertyEditResult::Applied);
}

TEST_F(CookProfileEditorTest, DeletingAnOwnedProfileRemovesItAndSelectsAnother)
{
    Editor.Select(IndexOf("nightly"));
    const std::uint64_t before = Editor.Revision();
    EXPECT_TRUE(Editor.Delete());
    EXPECT_TRUE(Project.CookProfiles.empty());
    EXPECT_GT(Editor.Revision(), before);
    EXPECT_LT(Editor.Selected(), Editor.Profiles().size());
}

TEST_F(CookProfileEditorTest, SaveWritesThroughTheProjectAndClearsTheChange)
{
    Editor.Select(IndexOf("nightly"));
    ASSERT_EQ(Commit("name", "Saved Name"), PropertyEditResult::Applied);
    ASSERT_TRUE(Editor.Save()) << Editor.Status();
    EXPECT_FALSE(Editor.Changed());
    ProjectDescriptor reloaded;
    ASSERT_TRUE(ProjectDescriptor::Load((Dir / "project.senchaproj").string(), reloaded, nullptr));
    ASSERT_EQ(reloaded.CookProfiles.size(), 1u);
    EXPECT_EQ(reloaded.CookProfiles.front().Name, "Saved Name");
}

TEST_F(CookProfileEditorTest, ADuplicateIdStopsTheSaveAndSaysWhy)
{
    CookProfile clash = Project.CookProfiles.front();
    Project.CookProfiles.push_back(clash);
    EXPECT_FALSE(Editor.Validate());
    EXPECT_NE(Editor.Status().find("Duplicate"), std::string::npos);
    EXPECT_FALSE(Editor.Save());
    EXPECT_FALSE(std::filesystem::exists(Dir / "project.senchaproj"));
}

TEST_F(CookProfileEditorTest, EachBrushCleanupStepIsAToggleOnAnOwnedProfileAndFixedOnABuiltIn)
{
    Editor.Select(IndexOf("nightly"));
    EXPECT_EQ(Commit("cleanup.resolveTJunctions", "false"), PropertyEditResult::Applied);
    EXPECT_EQ(Commit("cleanup.weldEverything", "true"), PropertyEditResult::Refused);
    const CookBrushCleanup& cleanup = Project.CookProfiles.front().BrushCleanup;
    EXPECT_TRUE(cleanup.RemoveHiddenFaces);
    EXPECT_TRUE(cleanup.MergeRedundantFaces);
    EXPECT_FALSE(cleanup.ResolveTJunctions);

    Editor.Select(IndexOf("full"));
    EXPECT_EQ(Commit("cleanup.removeHiddenFaces", "false"), PropertyEditResult::Refused);
    const std::vector<PropertyNode> nodes = Editor.Nodes();
    const auto group = std::ranges::find(nodes, std::string("cleanup"), &PropertyNode::Key);
    ASSERT_NE(group, nodes.end());
    ASSERT_EQ(group->Children.size(), kCookBrushCleanupSwitches.size());
    for (const PropertyNode& toggle : group->Children)
        EXPECT_TRUE(toggle.Descriptor.ReadOnly) << toggle.Key;
}

TEST_F(CookProfileEditorTest, TheProjectsDefaultIsOneProfileBuiltInOrItsOwn)
{
    EXPECT_EQ(Project.DefaultCookProfile, "full");
    Editor.Select(IndexOf("nightly"));
    EXPECT_EQ(Commit("default", "true"), PropertyEditResult::Applied);
    EXPECT_EQ(Project.DefaultCookProfile, "nightly");
    Editor.Select(IndexOf("no_lighting"));
    EXPECT_EQ(Commit("default", "true"), PropertyEditResult::Applied);
    EXPECT_EQ(Project.DefaultCookProfile, "no_lighting");
    EXPECT_EQ(Commit("default", "false"), PropertyEditResult::Applied);
    EXPECT_EQ(Project.DefaultCookProfile, "full");
    EXPECT_TRUE(Editor.Changed());
}

TEST_F(CookProfileEditorTest, CancellingTheDefaultLeavesTheOneThatWasDefault)
{
    Project.DefaultCookProfile = "no_lighting";
    Editor.Select(IndexOf("nightly"));
    ASSERT_TRUE(Editor.BeginEdit("default"));
    EXPECT_EQ(Editor.PreviewEdit("default", "true"), PropertyEditResult::Applied);
    Editor.CancelEdit("default");
    EXPECT_EQ(Project.DefaultCookProfile, "no_lighting");
}

TEST_F(CookProfileEditorTest, DeletingTheDefaultProfileLeavesTheFullCookAsDefault)
{
    Editor.Select(IndexOf("nightly"));
    ASSERT_EQ(Commit("default", "true"), PropertyEditResult::Applied);
    ASSERT_TRUE(Editor.Delete());
    EXPECT_EQ(Project.DefaultCookProfile, "full");
}

TEST_F(CookProfileEditorTest, EveryBakeSettingIsEditedOnTheProfileAndABadValueIsRefused)
{
    Editor.Select(IndexOf("nightly"));
    const CookProfile& owned = Project.CookProfiles.front();
    for (const CookBakeNumber& number : kCookBakeNumbers)
    {
        const std::string key = "bake." + std::string(number.Key);
        EXPECT_EQ(Commit(key, std::to_string(number.Min)), PropertyEditResult::Applied) << key;
        EXPECT_EQ(owned.Bake.*number.Field, number.Min) << key;
        EXPECT_EQ(Commit(key, "much"), PropertyEditResult::Refused) << key;
    }
    for (const CookBakeColor& color : kCookBakeColors)
    {
        const std::string key = "bake." + std::string(color.Key);
        EXPECT_EQ(Commit(key, "0.5, 0.25, 1"), PropertyEditResult::Applied) << key;
        EXPECT_EQ(owned.Bake.*color.Field, (CookLightColor{ 0.5, 0.25, 1.0 })) << key;
        EXPECT_EQ(Commit(key, "bright"), PropertyEditResult::Refused) << key;
    }
}
