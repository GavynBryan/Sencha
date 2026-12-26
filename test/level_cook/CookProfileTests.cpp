#include <cook/CookProfile.h>
#include <project/Project.h>

#include <core/io/FileBytes.h>
#include <core/json/JsonParser.h>
#include <render/RenderLight.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    const CookProfile* FindProfile(std::span<const CookProfile> profiles,
                                   std::string_view id)
    {
        const auto found = std::find_if(profiles.begin(), profiles.end(),
            [id](const CookProfile& profile) { return profile.Id == id; });
        return found != profiles.end() ? &*found : nullptr;
    }

    CookOutputDisposition Disposition(const CookProfile& profile,
                                      std::string_view family)
    {
        const auto found = std::find_if(profile.OutputPolicies.begin(),
            profile.OutputPolicies.end(),
            [family](const CookOutputPolicy& policy) { return policy.Family == family; });
        return found != profile.OutputPolicies.end()
            ? found->Disposition
            : CookOutputDisposition::Preserve;
    }
}

TEST(CookProfileTest, BuiltInsDescribeWorkAndPublicationSeparately)
{
    const std::span<const CookProfile> profiles = BuiltInCookProfiles();
    ASSERT_EQ(profiles.size(), 3u);

    const CookProfile* full = FindProfile(profiles, "full");
    const CookProfile* lighting = FindProfile(profiles, "lighting_only");
    const CookProfile* noLighting = FindProfile(profiles, "no_lighting");
    ASSERT_NE(full, nullptr);
    ASSERT_NE(lighting, nullptr);
    ASSERT_NE(noLighting, nullptr);

    EXPECT_TRUE(full->BuiltIn);
    EXPECT_NE(std::find(full->TargetSteps.begin(), full->TargetSteps.end(),
                        CookStepIds::Collision), full->TargetSteps.end());
    EXPECT_EQ(Disposition(*lighting, CookOutputFamilies::Structure),
              CookOutputDisposition::Preserve);
    EXPECT_EQ(Disposition(*lighting, CookOutputFamilies::DirectLightmap),
              CookOutputDisposition::Publish);
    EXPECT_EQ(Disposition(*noLighting, CookOutputFamilies::DirectLightmap),
              CookOutputDisposition::Withdraw);
    EXPECT_EQ(Disposition(*noLighting, CookOutputFamilies::IrradianceProbes),
              CookOutputDisposition::Withdraw);
}

TEST(CookProfileTest, ProjectProfilesRoundTripWithoutSerializingBuiltIns)
{
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path()
        / ("sencha_cook_profiles_" + std::to_string(
            reinterpret_cast<std::uintptr_t>(::testing::UnitTest::GetInstance())));
    fs::remove_all(root);
    fs::create_directories(root / "assets");

    ProjectDescriptor source;
    source.Name = "Profiles";
    source.GameModulePath = (root / "build/game.so").string();
    source.ContentRoots = { (root / "assets").string() };
    source.CookProfiles.push_back(CookProfile{
        .Id = "fast_geometry",
        .Name = "Fast Geometry",
        .TargetSteps = { std::string(CookStepIds::RenderMeshes) },
        .OutputPolicies = {
            CookOutputPolicy{ std::string(CookOutputFamilies::Structure),
                              CookOutputDisposition::Publish },
            CookOutputPolicy{ std::string(CookOutputFamilies::DirectLightmap),
                              CookOutputDisposition::Withdraw },
        },
    });

    const fs::path path = root / "project.senchaproj";
    std::string error;
    ASSERT_TRUE(source.Save(path.string(), &error)) << error;

    ProjectDescriptor loaded;
    ASSERT_TRUE(ProjectDescriptor::Load(path.string(), loaded, &error)) << error;
    ASSERT_EQ(loaded.CookProfiles.size(), 1u);
    EXPECT_EQ(loaded.CookProfiles.front().Id, "fast_geometry");
    EXPECT_FALSE(loaded.CookProfiles.front().BuiltIn);

    const std::vector<CookProfile> resolved = ResolveCookProfiles(loaded.CookProfiles);
    EXPECT_EQ(resolved.size(), BuiltInCookProfiles().size() + 1u);
    EXPECT_NE(FindProfile(resolved, "full"), nullptr);
    EXPECT_NE(FindProfile(resolved, "fast_geometry"), nullptr);

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(CookProfileTest, ProjectProfileCannotShadowBuiltInId)
{
    JsonValue profile(JsonValue::Object{
        { "id", JsonValue("full") },
        { "name", JsonValue("Replacement Full") },
        { "steps", JsonValue(JsonValue::Array{}) },
        { "outputs", JsonValue(JsonValue::Object{}) },
    });
    JsonValue profiles(JsonValue::Array{ std::move(profile) });

    std::vector<CookProfile> parsed;
    std::string error;
    EXPECT_FALSE(ReadCookProfiles(profiles, parsed, &error));
    EXPECT_NE(error.find("duplicate cook profile id"), std::string::npos);
}

namespace
{
    JsonValue ProfileJson(std::optional<JsonValue> cleanup)
    {
        JsonValue::Object object{
            { "id", JsonValue("mine") },
            { "name", JsonValue("Mine") },
            { "steps", JsonValue(JsonValue::Array{}) },
            { "outputs", JsonValue(JsonValue::Object{}) },
        };
        if (cleanup.has_value())
            object.emplace_back("brushCleanup", std::move(*cleanup));
        return JsonValue(JsonValue::Array{ JsonValue(std::move(object)) });
    }
}

TEST(CookProfileTest, ABakeAssumesTheLightTheRendererStartsWith)
{
    const CookBakeSettings bake;
    const RenderLightSet lights;
    for (int channel = 0; channel < 3; ++channel)
    {
        EXPECT_FLOAT_EQ(static_cast<float>(bake.SkyLight[channel]), lights.AmbientSky[channel]);
        EXPECT_FLOAT_EQ(static_cast<float>(bake.GroundLight[channel]), lights.AmbientGround[channel]);
    }
    EXPECT_FLOAT_EQ(static_cast<float>(bake.DiffuseWrap), lights.DiffuseWrap);
}

TEST(CookProfileTest, BrushCleanupIsOnByDefaultAndAnAbsentBlockOrKeyKeepsIt)
{
    for (const CookProfile& builtIn : BuiltInCookProfiles())
        EXPECT_EQ(builtIn.BrushCleanup, CookBrushCleanup{}) << builtIn.Id;
    EXPECT_TRUE(CookBrushCleanup{}.RemoveHiddenFaces);
    EXPECT_TRUE(CookBrushCleanup{}.MergeRedundantFaces);
    EXPECT_TRUE(CookBrushCleanup{}.ResolveTJunctions);

    std::vector<CookProfile> parsed;
    std::string error;
    ASSERT_TRUE(ReadCookProfiles(ProfileJson(std::nullopt), parsed, &error)) << error;
    EXPECT_EQ(parsed.front().BrushCleanup, CookBrushCleanup{});

    ASSERT_TRUE(ReadCookProfiles(
        ProfileJson(JsonValue(JsonValue::Object{ { "mergeRedundantFaces", JsonValue(false) } })), parsed, &error))
        << error;
    EXPECT_TRUE(parsed.front().BrushCleanup.RemoveHiddenFaces);
    EXPECT_FALSE(parsed.front().BrushCleanup.MergeRedundantFaces);
    EXPECT_TRUE(parsed.front().BrushCleanup.ResolveTJunctions);
}

TEST(CookProfileTest, BrushCleanupRoundTripsAndRefusesAValueThatIsNotABoolean)
{
    CookProfile profile{ .Id = "mine", .Name = "Mine" };
    profile.BrushCleanup = { .RemoveHiddenFaces = false, .MergeRedundantFaces = true, .ResolveTJunctions = false };
    const JsonValue written = WriteCookProfiles(std::span(&profile, 1));

    std::vector<CookProfile> parsed;
    std::string error;
    ASSERT_TRUE(ReadCookProfiles(written, parsed, &error)) << error;
    EXPECT_EQ(parsed.front().BrushCleanup, profile.BrushCleanup);

    EXPECT_FALSE(ReadCookProfiles(
        ProfileJson(JsonValue(JsonValue::Object{ { "resolveTJunctions", JsonValue("yes") } })), parsed, &error));
    EXPECT_NE(error.find("brushCleanup.resolveTJunctions"), std::string::npos) << error;
    EXPECT_FALSE(ReadCookProfiles(ProfileJson(JsonValue(true)), parsed, &error));
}

namespace
{
    // A profile whose bake block is `bake`; nothing, with what was wrong, when it is refused.
    std::optional<CookProfile> ProfileBaking(std::string_view bake, std::string& error)
    {
        const std::optional<JsonValue> json = JsonParse(
            std::format(R"([{{ "id": "mine", "name": "Mine", "steps": [], "outputs": {{}}, "bake": {} }}])", bake));
        std::vector<CookProfile> parsed;
        if (!json || !ReadCookProfiles(*json, parsed, &error))
            return std::nullopt;
        return parsed.front();
    }
}

TEST(CookProfileTest, BakeSettingsRoundTripAndAnAbsentKeyKeepsItsDefault)
{
    CookProfile profile{ .Id = "mine", .Name = "Mine" };
    for (const CookBakeNumber& number : kCookBakeNumbers)
        profile.Bake.*number.Field = number.Max;
    for (const CookBakeColor& color : kCookBakeColors)
        profile.Bake.*color.Field = { 0.5, 0.25, 2.0 };
    std::vector<CookProfile> parsed;
    std::string error;
    ASSERT_TRUE(ReadCookProfiles(WriteCookProfiles(std::span(&profile, 1)), parsed, &error)) << error;
    EXPECT_EQ(parsed.front().Bake, profile.Bake);

    const std::optional<CookProfile> partly = ProfileBaking(R"({ "cellSize": 8 })", error);
    ASSERT_TRUE(partly.has_value()) << error;
    CookBakeSettings expected;
    expected.CellSize = 8.0;
    EXPECT_EQ(partly->Bake, expected);
}

TEST(CookProfileTest, ABakeSettingThatMakesNoSenseIsRefusedByName)
{
    for (const auto& [bake, named] : std::vector<std::pair<std::string_view, std::string_view>>{
             { R"("fast")", "bake must be an object" },
             { R"({ "cellSize": 0 })", "bake.cellSize" },
             { R"({ "cellSize": 5000 })", "bake.cellSize" },
             { R"({ "occlusionRays": "many" })", "bake.occlusionRays" },
             { R"({ "skyLight": [1, 1] })", "bake.skyLight" },
             { R"({ "groundLight": [0, -1, 0] })", "bake.groundLight" },
         })
    {
        std::string error;
        EXPECT_FALSE(ProfileBaking(bake, error).has_value()) << bake;
        EXPECT_NE(error.find(named), std::string::npos) << error;
    }
}

namespace
{
    class ProjectFileCookProfiles : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            Dir = std::filesystem::temp_directory_path()
                / (std::string("sencha_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
            std::filesystem::remove_all(Dir);
            std::filesystem::create_directories(Dir);
        }
        void TearDown() override { std::filesystem::remove_all(Dir); }

        [[nodiscard]] std::string File() const { return (Dir / "project.senchaproj").string(); }

        [[nodiscard]] bool Load(std::string_view text, ProjectDescriptor& project, std::string& error) const
        {
            return WriteFileText(File(), text) && ProjectDescriptor::Load(File(), project, &error);
        }

        std::filesystem::path Dir;
    };
}

TEST_F(ProjectFileCookProfiles, WhatThisBuildDoesNotKnowSurvivesASave)
{
    ProjectDescriptor project;
    std::string error;
    ASSERT_TRUE(Load(R"({ "name": "P", "gameModule": "", "contentRoots": ["assets"], "later": { "x": 1 },
        "cookProfiles": [{ "id": "mine", "name": "Mine", "steps": [], "outputs": {}, "laterStep": 2,
                           "brushCleanup": { "laterSwitch": 3 }, "bake": { "laterSetting": 4 } }] })",
                     project, error)) << error;
    project.CookProfiles.front().Bake.CellSize = 8.0;
    ASSERT_TRUE(project.Save(File(), &error)) << error;

    const std::optional<JsonValue> saved = JsonParseFile(File());
    ASSERT_TRUE(saved.has_value());
    EXPECT_EQ(saved->Find("later")->Find("x")->AsNumber(), 1.0);
    const JsonValue& profile = saved->Find("cookProfiles")->AsArray().front();
    EXPECT_EQ(profile.Find("laterStep")->AsNumber(), 2.0);
    EXPECT_EQ(profile.Find("brushCleanup")->Find("laterSwitch")->AsNumber(), 3.0);
    EXPECT_EQ(profile.Find("bake")->Find("laterSetting")->AsNumber(), 4.0);
    EXPECT_EQ(profile.Find("bake")->Find("cellSize")->AsNumber(), 8.0);
}

TEST_F(ProjectFileCookProfiles, TheDefaultIsTheFullCookUntilTheProjectNamesAnother)
{
    ProjectDescriptor project;
    std::string error;
    ASSERT_TRUE(Load(R"({ "name": "P", "gameModule": "", "contentRoots": ["assets"], "defaultCookProfile": "no_lighting" })", project, error))
        << error;
    EXPECT_EQ(project.DefaultCookProfile, "no_lighting");
    ASSERT_TRUE(project.Save(File(), &error)) << error;
    ProjectDescriptor again;
    ASSERT_TRUE(ProjectDescriptor::Load(File(), again, &error)) << error;
    EXPECT_EQ(again.DefaultCookProfile, "no_lighting");

    ASSERT_TRUE(Load(R"({ "name": "P", "gameModule": "", "contentRoots": ["assets"] })", again, error)) << error;
    EXPECT_EQ(again.DefaultCookProfile, "full");
    EXPECT_FALSE(Load(R"({ "name": "P", "gameModule": "", "contentRoots": ["assets"], "defaultCookProfile": "gone" })", again, error));
    EXPECT_NE(error.find("'gone'"), std::string::npos) << error;
}
