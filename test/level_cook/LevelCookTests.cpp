#include "cook/DocumentCook.h"
#include "document/EditorDocument.h"
#include "cook/LinkCook.h"
#include "CookedSmapReaders.h"
#include "document/DocumentSerialization.h"
#include "../support/CookedContent.h"
#include "../support/WavBytes.h"

#include <assets/cook/CookPrune.h>
#include <assets/cook/CookedCache.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetPath.h>
#include <core/assets/AssetManifest.h>
#include <core/assets/AssetKindRegistry.h>
#include <core/assets/AssetRegistry.h>
#include <core/io/FileBytes.h>
#include <core/json/JsonValue.h>
#include <core/logging/LoggingProvider.h>
#include <jobs/AsyncTaskQueue.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <memory>
#include <optional>
#include <vector>

namespace
{
    namespace fs = std::filesystem;

    class LevelCookTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { RegisterDocumentSerializers(); }

        void SetUp() override
        {
            Root = fs::temp_directory_path()
                / ("sencha_levelcook_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
            fs::remove_all(Root);
            fs::create_directories(Root);

            // A material on disk so the manifest can hash + resolve it.
            WriteFile("materials/dev/gray.smat", "{}");
        }
        void TearDown() override { std::error_code ec; fs::remove_all(Root, ec); }

        void WriteFile(const std::string& rel, std::string_view contents)
        {
            const fs::path p = Root / rel;
            fs::create_directories(p.parent_path());
            std::ofstream(p, std::ios::trunc) << contents;
        }

        // Authors a two-brush level (brushes far enough apart to land in separate
        // 16m cells) and saves it through the real EditorDocument save path.
        fs::path AuthorTwoBrushLevel()
        {
            EditorDocument doc(Logging);
            doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
            doc.GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
            doc.GetScene().CreateBrush(Vec3d{ 100, 0, 0 });

            const fs::path levelPath = Root / "levels/test.sscene";
            fs::create_directories(levelPath.parent_path());
            EXPECT_TRUE(doc.SaveAs(levelPath.generic_string()));
            return levelPath;
        }

        fs::path Root;
        LoggingProvider Logging; // sink-less: a silent no-op for headless cooks
    };
}

TEST_F(LevelCookTest, CooksPerCellMeshesAndScene)
{
    const fs::path levelPath = AuthorTwoBrushLevel();

    const DocumentCookResult result = CookDocument(levelPath, Root);
    ASSERT_TRUE(result.Success) << result.Error;

    // Two far-apart brushes -> two cells -> two Generated meshes, each on disk.
    EXPECT_EQ(result.CellCount, 2u);
    ASSERT_EQ(result.GeneratedMeshPaths.size(), 2u);
    for (const std::string& meshPath : result.GeneratedMeshPaths)
    {
        const std::string rel = meshPath.substr(std::string("asset://").size());
        EXPECT_TRUE(fs::exists(Root / ".cooked" / rel)) << meshPath;
    }

    EXPECT_TRUE(fs::exists(result.CookedScenePath));

    // The cooked scene is brush-free and carries a StaticMesh-per-cell with a
    // materials array (the per-cell, per-section binding).
    const SmapContents cooked = ReadCookedScene(result.CookedScenePath);

    std::size_t staticMeshEntities = 0;
    for (const SmapEntityRecord& entity : cooked.Entities)
    {
        EXPECT_EQ(FindCookedComponent(entity, "brush"), nullptr); // no brushes survive the cook
        if (const JsonValue* sm = FindCookedComponent(entity, "StaticMesh"))
        {
            ++staticMeshEntities;
            ASSERT_NE(sm->Find("materials"), nullptr);
            EXPECT_TRUE(sm->Find("materials")->IsArray());
        }
    }
    EXPECT_EQ(staticMeshEntities, 2u);
}

TEST_F(LevelCookTest, ALevelsCookMakesTheClipOfASoundBesideIt)
{
    fs::create_directories(Root / "audio");
    ASSERT_TRUE(WriteFileBytes(Root / "audio/beep.wav", MakeWavBytes(8000, 1, std::vector<std::int16_t>{ 0, 8000, 0, -8000 })));
    const DocumentCookResult result = CookDocument(AuthorTwoBrushLevel(), Root);
    ASSERT_TRUE(result.Success) << result.Error;
    EXPECT_TRUE(fs::exists(Root / ".cooked/audio/beep.wav.sclip"));
}

TEST_F(LevelCookTest, TheProfileSaysHowLargeACellIs)
{
    const fs::path level = AuthorTwoBrushLevel();
    const auto meshes = [&](double cellSize) {
        CookProfile profile = BuiltInCookProfiles().front();
        profile.Bake.CellSize = cellSize;
        const DocumentCookResult result = CookDocument(level, Root, nullptr, nullptr, { .Profile = &profile });
        EXPECT_TRUE(result.Success) << result.Error;
        EXPECT_FALSE(result.CacheHit);
        return ReadCookedScene(Root / ".cooked/levels/test.smap").Entities.size();
    };
    EXPECT_EQ(meshes(16.0), 2u);
    EXPECT_EQ(meshes(1024.0), 1u);
}

TEST_F(LevelCookTest, CooksLiveDocumentWithoutSavingOrMutatingIt)
{
    // A never-saved document: a brush plus a non-brush entity (a camera) that must
    // pass through the cook unchanged, standing in for any game component entity.
    EditorDocument doc(Logging);
    doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
    doc.GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    const EntityId camera = doc.GetScene().CreateCamera(Vec3d{ 0, 2, 5 });
    const std::size_t entityCountBefore = doc.GetScene().GetAllEntities().size();

    const DocumentCookResult result = CookDocument(doc, "live", Root, Logging);
    ASSERT_TRUE(result.Success) << result.Error;
    EXPECT_EQ(result.CellCount, 1u);

    // The live overload snapshots internally: the editor's document is untouched
    // (its brush and camera both survive, unlike the throwaway the cook mutated).
    EXPECT_EQ(doc.GetScene().GetAllEntities().size(), entityCountBefore);
    EXPECT_TRUE(doc.GetScene().HasEntity(camera));

    // The cooked scene drops brushes, emits one cell StaticMesh, and passes the
    // camera entity through.
    const SmapContents cooked = ReadCookedScene(result.CookedScenePath);

    int cameras = 0, staticMeshes = 0, brushes = 0;
    for (const SmapEntityRecord& entity : cooked.Entities)
    {
        cameras += FindCookedComponent(entity, "Camera") != nullptr;
        staticMeshes += FindCookedComponent(entity, "StaticMesh") != nullptr;
        brushes += FindCookedComponent(entity, "brush") != nullptr;
    }
    EXPECT_EQ(cameras, 1);
    EXPECT_EQ(staticMeshes, 1);
    EXPECT_EQ(brushes, 0);
}

TEST_F(LevelCookTest, ImmutableCookInputRunsThroughAsyncTaskHandoff)
{
    EditorDocument document(Logging);
    document.SetDefaultMaterial(
        AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
    document.GetScene().CreateBrush(Vec3d{ 0, 0, 0 });

    std::string error;
    std::optional<DocumentCookInput> input = CollectLevelCookInput(
        document, Root, Logging, nullptr, {}, &error);
    ASSERT_TRUE(input.has_value()) << error;

    auto inputBox = std::make_shared<std::optional<DocumentCookInput>>(
        std::move(*input));
    std::optional<DocumentCookResult> committed;
    AsyncTaskQueue tasks(0);
    const AsyncTaskHandle handle = tasks.Submit<DocumentCookResult>(
        [inputBox, this]() mutable
        {
            LoggingProvider workerLogging;
            DocumentCookInput value = std::move(inputBox->value());
            inputBox->reset();
            return ExecuteDocumentCook(std::move(value), "async",
                                       "levels/async.sscene", Root,
                                       workerLogging);
        },
        [&committed](DocumentCookResult result)
        {
            committed = std::move(result);
        });
    EXPECT_TRUE(handle.IsValid());

    // The worker owns a snapshot. Later authoring cannot leak into its output.
    document.GetScene().CreateBrush(Vec3d{ 100, 0, 0 });
    EXPECT_EQ(tasks.PumpWork(), 1u);
    EXPECT_EQ(tasks.DrainCompletions(), 1u);
    ASSERT_TRUE(committed.has_value());
    ASSERT_TRUE(committed->Success) << committed->Error;
    EXPECT_EQ(committed->CellCount, 1u);
}

TEST_F(LevelCookTest, ReusesMatchingCookAndRecooksWhenArtifactIsMissing)
{
    const fs::path levelPath = AuthorTwoBrushLevel();
    const DocumentCookResult first = CookDocument(levelPath, Root);
    ASSERT_TRUE(first.Success) << first.Error;
    EXPECT_FALSE(first.CacheHit);

    const DocumentCookResult cached = CookDocument(levelPath, Root);
    ASSERT_TRUE(cached.Success) << cached.Error;
    EXPECT_TRUE(cached.CacheHit);
    EXPECT_EQ(cached.ContentHash, first.ContentHash);
    EXPECT_EQ(cached.CellCount, first.CellCount);
    EXPECT_EQ(cached.GeneratedMeshPaths, first.GeneratedMeshPaths);

    ASSERT_FALSE(cached.GeneratedMeshPaths.empty());
    const std::string rel = cached.GeneratedMeshPaths.front().substr(
        std::string("asset://").size());
    fs::remove(Root / ".cooked" / rel);

    const DocumentCookResult repaired = CookDocument(levelPath, Root);
    ASSERT_TRUE(repaired.Success) << repaired.Error;
    EXPECT_FALSE(repaired.CacheHit);
    EXPECT_TRUE(fs::exists(Root / ".cooked" / rel));
}

// One level cooked on its own and as a world's zone: each cook publishes its own
// files and records them by themselves.
TEST_F(LevelCookTest, ALevelCookedAsAZoneDoesNotStandInForItsOwnCook)
{
    const fs::path levelPath = AuthorTwoBrushLevel();
    const DocumentCookOptions asZone{ .OutputNamespace = "_world-generations/world/1" };

    const DocumentCookResult alone = CookDocument(levelPath, Root);
    ASSERT_TRUE(alone.Success) << alone.Error;
    const DocumentCookResult zone = CookDocument(levelPath, Root, nullptr, nullptr, asZone);
    ASSERT_TRUE(zone.Success) << zone.Error;
    EXPECT_FALSE(zone.CacheHit);
    EXPECT_TRUE(fs::exists(zone.CookedScenePath));
    EXPECT_NE(zone.CookedScenePath, alone.CookedScenePath);

    std::ofstream(alone.CookedScenePath, std::ios::trunc) << "stale";
    const DocumentCookResult again = CookDocument(levelPath, Root);
    ASSERT_TRUE(again.Success) << again.Error;
    EXPECT_FALSE(again.CacheHit);
    EXPECT_GT(fs::file_size(alone.CookedScenePath), std::string_view("stale").size());

    const DocumentCookResult cached = CookDocument(levelPath, Root);
    EXPECT_TRUE(cached.CacheHit);
    EXPECT_TRUE(CookDocument(levelPath, Root, nullptr, nullptr, asZone).CacheHit)
        << "nor did the level's cook replace the zone's record";
}

TEST_F(LevelCookTest, ACookedSceneGoesByTheIdItsSourceStates)
{
    const fs::path levelPath = AuthorTwoBrushLevel();
    ASSERT_TRUE(CookDocument(levelPath, Root).Success);
    LoggingProvider logging;
    AssetRegistry registry(logging);
    (void)MountContentRoot(ResolveContentRoot(Root), registry, BuiltinAssetKindRegistry(), logging);

    const AssetRecord* scene = registry.FindByPath("asset://levels/test.smap");
    ASSERT_NE(scene, nullptr);
    CookedCacheIndex index;
    ASSERT_TRUE(CookedCacheIndex::LoadFromFile((Root / ".cooked/index.json").generic_string(), index));
    const std::vector<const CookedSourceEntry*> entries = index.OfSource("levels/test.sscene");
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(scene->Id, entries.front()->SourceId);
}

TEST_F(LevelCookTest, EverythingACookedSceneNamesIsMounted)
{
    const fs::path levelPath = AuthorTwoBrushLevel();
    ASSERT_TRUE(CookDocument(levelPath, Root).Success);

    LoggingProvider logging;
    AssetRegistry registry(logging);
    (void)MountContentRoot(ResolveContentRoot(Root), registry, BuiltinAssetKindRegistry(), logging);

    // Every asset the cooked scene depends on must resolve to a registered record
    // going by the id the scene names it by. This is the headless proof that a
    // host can find everything a cooked level points at (the registration gate),
    // independent of GPU-backed mesh/material residency.
    const SmapContents cooked = ReadCookedScene(Root / ".cooked/levels/test.smap");
    ASSERT_FALSE(cooked.Dependencies.empty());
    for (const SmapDependency& dependency : cooked.Dependencies)
    {
        const AssetRecord* record = registry.FindByPath(dependency.Path);
        ASSERT_NE(record, nullptr) << "unresolved ref: " << dependency.Path;
        EXPECT_EQ(record->Id, dependency.Id) << dependency.Path;
    }

    // The generated cell meshes specifically are discovered from the overlay.
    EXPECT_NE(registry.FindByPath("asset://levels/test/cell_0_0_0.smesh"), nullptr);
    EXPECT_NE(registry.FindByPath("asset://levels/test/cell_6_0_0.smesh"), nullptr);
}

TEST_F(LevelCookTest, RecookKeepsStableIds)
{
    const fs::path levelPath = AuthorTwoBrushLevel();

    const auto idsOf = [&] {
        std::vector<std::pair<std::string, AssetId>> ids;
        for (const SmapDependency& dependency : ReadCookedScene(Root / ".cooked/levels/test.smap").Dependencies)
            ids.emplace_back(dependency.Path, dependency.Id);
        std::ranges::sort(ids);
        return ids;
    };
    ASSERT_TRUE(CookDocument(levelPath, Root).Success);
    const auto first = idsOf();
    ASSERT_TRUE(CookDocument(levelPath, Root).Success);
    EXPECT_EQ(idsOf(), first);
    EXPECT_NE(std::ranges::find(first, std::string("asset://levels/test/cell_0_0_0.smesh"),
                                &std::pair<std::string, AssetId>::first),
              first.end());
}

TEST_F(LevelCookTest, ACellALevelNoLongerHasTakesItsMeshWithIt)
{
    const fs::path level = AuthorTwoBrushLevel();
    RuntimeAssets assets(Logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{});
    ListAndMount(Root, assets, Logging);
    const DocumentCookResult before = CookDocument(level, Root, &Logging, &assets);
    ASSERT_TRUE(before.Success) << before.Error;
    ASSERT_EQ(before.GeneratedMeshPaths.size(), 2u);
    WriteFile(".cooked/levels/test/mine.smesh.bak", "kept by hand");

    {
        EditorDocument doc(Logging);
        doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
        doc.GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
        ASSERT_TRUE(doc.SaveAs(level.generic_string()));
    }
    const DocumentCookResult after = CookDocument(level, Root, &Logging, &assets);
    ASSERT_TRUE(after.Success) << after.Error;
    ASSERT_EQ(after.GeneratedMeshPaths.size(), 1u);

    for (const std::string& mesh : before.GeneratedMeshPaths)
    {
        const bool lives = mesh == after.GeneratedMeshPaths.front();
        EXPECT_EQ(fs::exists(Root / ".cooked" / ContentRelativePath(mesh)), lives) << mesh;
        EXPECT_EQ(assets.Registry.FindByPath(mesh) != nullptr, lives) << mesh;
    }
    EXPECT_TRUE(fs::exists(Root / ".cooked/levels/test/mine.smesh.bak"));
}

TEST_F(LevelCookTest, PruneRemovesArtifactsWhenLevelDeleted)
{
    const fs::path levelPath = AuthorTwoBrushLevel();
    const DocumentCookResult result = CookDocument(levelPath, Root);
    ASSERT_TRUE(result.Success);

    fs::remove(levelPath); // the level was deleted from the project

    CookedCacheIndex index;
    ASSERT_TRUE(CookedCacheIndex::LoadFromFile((Root / ".cooked/index.json").generic_string(), index));
    const std::vector<CookedSourceEntry> dropped = DropGoneSources(index, { &Root, 1 });
    EXPECT_EQ(dropped.size(), 1u);
    DeleteDroppedArtifacts(dropped, index, Root);
    EXPECT_TRUE(index.OfSource("levels/test.sscene").empty());
    EXPECT_FALSE(fs::exists(Root / ".cooked/levels/test.smap"));

    for (const std::string& meshPath : result.GeneratedMeshPaths)
    {
        const std::string rel = meshPath.substr(std::string("asset://").size());
        EXPECT_FALSE(fs::exists(Root / ".cooked" / rel)) << meshPath;
    }
}
