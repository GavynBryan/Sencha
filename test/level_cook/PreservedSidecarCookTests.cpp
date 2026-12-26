#include "CookedSmapReaders.h"
#include "cook/CookGraph.h"
#include "cook/DocumentCook.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"

#include "../support/CapturedLog.h"
#include "../support/NavigationSettingsFixture.h"
#include "../support/ReadBytes.h"

#include <core/assets/AssetId.h>
#include <core/assets/AssetRef.h>
#include <core/logging/LoggingProvider.h>
#include <physics/CollisionFile.h>
#include <render/IrradianceVolumeComponent.h>
#include <render/PointLightComponent.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace
{
namespace fs = std::filesystem;

// A lit floor cooked once with all four sidecars, for a second cook that bakes none of them.
class PreservedSidecarCookTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        Root = fs::temp_directory_path()
            / ("sencha_preserved_" + std::string(testing::UnitTest::GetInstance()->current_test_info()->name()) + "_"
               + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        fs::remove_all(Root);
        Write("materials/dev/gray.smat", "{}");
        WriteTestNavigationSettings(Root);

        LoggingProvider logging;
        EditorDocument doc(logging);
        doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
        EditorScene& scene = doc.GetScene();
        scene.CreateBrush(Vec3d{ 5, -0.5f, 5 }, Vec3d{ 5, 0.5f, 5 });
        PointLightComponent light;
        light.Intensity = 40.0f;
        light.Range = 12.0f;
        scene.GetRegistry().Components.AddComponent(scene.CreateEntity(Vec3d{ 5, 3, 5 }), light);
        IrradianceVolumeComponent volume;
        volume.HalfExtents = Vec3d(1.0f, 1.0f, 1.0f);
        volume.CellSize = 1.0f;
        scene.GetRegistry().Components.AddComponent(scene.CreateEntity(Vec3d{ 5, 2, 5 }), volume);
        Level = Root / "levels/hall.json";
        fs::create_directories(Level.parent_path());
        ASSERT_TRUE(doc.SaveAs(Level.generic_string()));

        const DocumentCookResult cooked = CookDocument(Level, Root);
        ASSERT_TRUE(cooked.Success) << cooked.Error;
        First = Sidecars();
        ASSERT_TRUE(First.Collision && First.Probes && First.Navigation && First.Acoustics);
    }

    void TearDown() override
    {
        std::error_code ec;
        fs::remove_all(Root, ec);
    }

    void Write(const fs::path& relative, std::string_view text) const
    {
        fs::create_directories((Root / relative).parent_path());
        std::ofstream(Root / relative, std::ios::binary | std::ios::trunc) << text;
    }

    void WriteLevelWithoutBrushes() const
    {
        LoggingProvider logging;
        EditorDocument doc(logging);
        doc.GetScene().CreateEntity(Vec3d{ 0, 0, 0 });
        ASSERT_TRUE(doc.SaveAs(Level.generic_string()));
    }

    [[nodiscard]] static CookProfile RenderMeshesOnly()
    {
        CookProfile profile;
        profile.Id = "render_meshes_only_test";
        profile.Name = "Render Meshes Only Test";
        profile.TargetSteps = { std::string(CookStepIds::RenderMeshes) };
        return profile;
    }

    [[nodiscard]] DocumentCookResult CookRenderMeshesOnly(LoggingProvider* logging = nullptr) const
    {
        const CookProfile profile = RenderMeshesOnly();
        return CookDocument(Level, Root, logging, nullptr, DocumentCookOptions{ .Profile = &profile });
    }

    [[nodiscard]] SmapSidecars Sidecars() const
    {
        return ReadCookedScene(Root / ".cooked/levels/hall.smap").Sidecars;
    }

    [[nodiscard]] static std::size_t DroppedFiles(const DocumentCookResult& result)
    {
        return static_cast<std::size_t>(
            std::ranges::count(result.Diagnostics, "publication.preserved_unreadable", &CookDiagnostic::Rule));
    }

    static constexpr std::string_view kCollision = ".cooked/levels/hall/collision.scol";
    static constexpr std::string_view kProbes = ".cooked/levels/hall/probes.sprobe";
    static constexpr std::string_view kNavigation = ".cooked/levels/hall/navigation.snav";
    static constexpr std::string_view kAcoustics = ".cooked/levels/hall/acoustics.sacoustic";

    fs::path Root;
    fs::path Level;
    SmapSidecars First;
};
} // namespace

TEST_F(PreservedSidecarCookTest, ACookThatBakesNoneStillNamesThemAll)
{
    const DocumentCookResult result = CookRenderMeshesOnly();
    ASSERT_TRUE(result.Success) << result.Error;
    EXPECT_EQ(DroppedFiles(result), 0u);

    const SmapSidecars after = Sidecars();
    ASSERT_TRUE(after.Collision && after.Probes && after.Navigation && after.Acoustics);
    for (const auto& [kept, first] : { std::pair{ &after.Collision->Shape, &First.Collision->Shape },
                                       std::pair{ &*after.Probes, &*First.Probes },
                                       std::pair{ &*after.Navigation, &*First.Navigation },
                                       std::pair{ &*after.Acoustics, &*First.Acoustics } })
    {
        EXPECT_EQ(kept->Path, first->Path);
        EXPECT_EQ(kept->Id, first->Id);
        EXPECT_EQ(kept->Id, AssetIdOfPath(kept->Path));
    }
    EXPECT_EQ(after.Collision->Origin.X, First.Collision->Origin.X);
}

TEST_F(PreservedSidecarCookTest, AZoneWhoseContentChangedKeepsTheCollisionOfItsLastCook)
{
    DocumentCookOptions asZone{ .OutputNamespace = "_world-generations/world/1" };
    const DocumentCookResult before = CookDocument(Level, Root, nullptr, nullptr, asZone);
    ASSERT_TRUE(before.Success) << before.Error;
    const std::string shape = ReadCookedScene(before.CookedScenePath).Sidecars.Collision.value().Shape.Path;

    WriteLevelWithoutBrushes();
    const CookProfile profile = RenderMeshesOnly();
    asZone.Profile = &profile;
    const DocumentCookResult after = CookDocument(Level, Root, nullptr, nullptr, asZone);
    ASSERT_TRUE(after.Success) << after.Error;
    ASSERT_NE(after.CookedScenePath, before.CookedScenePath);
    EXPECT_EQ(ReadCookedScene(after.CookedScenePath).Sidecars.Collision.value().Shape.Path, shape);
}

TEST_F(PreservedSidecarCookTest, WithdrawnCollisionIsNoLongerNamed)
{
    CookProfile profile;
    profile.Id = "no_collision_test";
    profile.Name = "No Collision Test";
    profile.TargetSteps = { std::string(CookStepIds::RenderMeshes) };
    profile.OutputPolicies = { { std::string(CookOutputFamilies::Collision), CookOutputDisposition::Withdraw } };
    const DocumentCookResult result =
        CookDocument(Level, Root, nullptr, nullptr, DocumentCookOptions{ .Profile = &profile });
    ASSERT_TRUE(result.Success) << result.Error;
    EXPECT_FALSE(Sidecars().Collision.has_value());
    EXPECT_FALSE(fs::exists(Root / kCollision));
    EXPECT_TRUE(Sidecars().Probes.has_value());
}

TEST_F(PreservedSidecarCookTest, AProfileChangedToWithdrawCollisionIsNotUpToDate)
{
    CookProfile profile = BuiltInCookProfiles().front();
    profile.Id = "of_the_project";
    const DocumentCookOptions options{ .Profile = &profile };
    ASSERT_TRUE(CookDocument(Level, Root, nullptr, nullptr, options).Success);
    ASSERT_TRUE(CookDocument(Level, Root, nullptr, nullptr, options).CacheHit);

    std::ranges::find(profile.OutputPolicies, CookOutputFamilies::Collision, &CookOutputPolicy::Family)->Disposition =
        CookOutputDisposition::Withdraw;
    const DocumentCookResult result = CookDocument(Level, Root, nullptr, nullptr, options);
    ASSERT_TRUE(result.Success) << result.Error;
    EXPECT_FALSE(result.CacheHit);
    EXPECT_FALSE(Sidecars().Collision.has_value());
    EXPECT_FALSE(fs::exists(Root / kCollision));
    EXPECT_TRUE(CookDocument(Level, Root, nullptr, nullptr, options).CacheHit);
}

TEST_F(PreservedSidecarCookTest, ALevelWithNothingLeftToStandOnDropsItsCollision)
{
    WriteLevelWithoutBrushes();
    ASSERT_TRUE(CookDocument(Level, Root).Success);
    EXPECT_FALSE(Sidecars().Collision.has_value());
    EXPECT_FALSE(fs::exists(Root / kCollision));
}

TEST_F(PreservedSidecarCookTest, AnyButCollisionThatAreGoneAreDroppedAndReported)
{
    fs::remove(Root / kProbes);
    fs::remove(Root / kNavigation);
    fs::remove(Root / kAcoustics);

    const DocumentCookResult result = CookRenderMeshesOnly();
    ASSERT_TRUE(result.Success) << result.Error;
    EXPECT_EQ(DroppedFiles(result), 3u);
    EXPECT_FALSE(Sidecars().Probes.has_value());
    EXPECT_FALSE(Sidecars().Navigation.has_value());
    EXPECT_FALSE(Sidecars().Acoustics.has_value());
}

TEST_F(PreservedSidecarCookTest, CollisionThisBuildCannotReadIsBakedAgain)
{
    const std::vector<std::byte> baked = ReadBytes(Root / kCollision);
    Write(kCollision, "a shape from before it had a header");

    const DocumentCookResult result = CookRenderMeshesOnly();
    ASSERT_TRUE(result.Success) << result.Error;
    EXPECT_TRUE(Sidecars().Collision.has_value());
    EXPECT_EQ(ReadBytes(Root / kCollision), baked);
}

TEST_F(PreservedSidecarCookTest, ASceneThisBuildCannotReadHasItsCollisionBakedAgain)
{
    Write(".cooked/levels/hall.smap", "a scene of another version");

    const DocumentCookResult result = CookRenderMeshesOnly();
    ASSERT_TRUE(result.Success) << result.Error;
    EXPECT_TRUE(Sidecars().Collision.has_value());
}

TEST_F(PreservedSidecarCookTest, AnyButCollisionThisBuildCannotReadAreDroppedAndReported)
{
    Write(kProbes, "probes of another version");
    Write(kNavigation, "navigation of another version");
    Write(kAcoustics, "acoustics of another version");

    const DocumentCookResult result = CookRenderMeshesOnly();
    ASSERT_TRUE(result.Success) << result.Error;
    EXPECT_EQ(DroppedFiles(result), 3u);
    const SmapSidecars after = Sidecars();
    EXPECT_FALSE(after.Probes.has_value());
    EXPECT_FALSE(after.Navigation.has_value());
    EXPECT_FALSE(after.Acoustics.has_value());
    EXPECT_TRUE(after.Collision.has_value());
    EXPECT_FALSE(fs::exists(Root / kProbes));
    EXPECT_FALSE(fs::exists(Root / kNavigation));
    EXPECT_FALSE(fs::exists(Root / kAcoustics));
}

TEST_F(PreservedSidecarCookTest, AForcedRecookWritesTheSameBytes)
{
    const auto cooked = [&] {
        std::vector<std::vector<std::byte>> files;
        for (const std::string_view file : { std::string_view(".cooked/levels/hall.smap"), kCollision, kProbes, kNavigation,
                                             kAcoustics })
            files.push_back(ReadBytes(Root / file));
        return files;
    };
    const auto first = cooked();
    DocumentCookOptions options;
    options.ForceRebuild = true;
    ASSERT_TRUE(CookDocument(Level, Root, nullptr, nullptr, options).Success);
    EXPECT_EQ(cooked(), first);
}

TEST_F(PreservedSidecarCookTest, WhatACookReportsIsAlsoLogged)
{
    fs::remove(Root / kProbes);
    LoggingProvider logging;
    const CapturedLog& log = logging.AddSink<CapturedLog>();
    ASSERT_TRUE(CookRenderMeshesOnly(&logging).Success);
    ASSERT_EQ(log.Warnings().size(), 1u);
    EXPECT_NE(log.Warnings().front().find("probes.sprobe"), std::string::npos) << log.Warnings().front();
}
