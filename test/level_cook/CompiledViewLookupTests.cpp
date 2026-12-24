// The compiled view finds a cook on disk again, so a cook from an earlier
// editor session shows too: the paths it looks up must be exactly the files a
// level cook and a world cook publish.

#include "document/DocumentCook.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/WorldCook.h"
#include "document/WorldDocument.h"
#include "document/PublishedCook.h"

#include <assets/material/MaterialFormat.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/logging/LoggingProvider.h>
#include <render/StaticMeshComponent.h>
#include <world/registry/Registry.h>
#include <world/registry/SceneRegistryInitialization.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/serialization/SceneSerializer.h>
#include <world/transform/TransformComponents.h>

#include "../support/ReadBytes.h"
#include "../support/CookedContent.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

namespace
{
    namespace fs = std::filesystem;

    class CompiledViewLookupTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { RegisterDocumentSerializers(); }

        void SetUp() override
        {
            Root = fs::temp_directory_path()
                / ("sencha_compiledview_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
            fs::remove_all(Root);
            fs::create_directories(Root / "materials/dev");
            // A material that loads, since the compiled view loads what it names.
            std::ofstream(Root / "materials/dev/gray.smat", std::ios::trunc)
                << "{\"version\": " << kSmatVersion << "}";
        }
        void TearDown() override
        {
            std::error_code ec;
            fs::remove_all(Root, ec);
        }

        fs::path Root;
        LoggingProvider Logging; // sink-less: silent
    };
}

TEST_F(CompiledViewLookupTest, FindsTheSceneALevelCookPublished)
{
    EditorDocument doc(Logging);
    doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
    doc.GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    EXPECT_TRUE(StandaloneCookScenePath(Root, doc).empty()) << "an unsaved level has no cook to find";

    const fs::path levelPath = Root / "levels/room.sscene";
    fs::create_directories(levelPath.parent_path());
    ASSERT_TRUE(doc.SaveAs(levelPath.generic_string()));

    const DocumentCookResult cooked = CookDocument(levelPath, Root, 16.0);
    ASSERT_TRUE(cooked.Success) << cooked.Error;
    EXPECT_EQ(StandaloneCookScenePath(Root, doc), cooked.CookedScenePath);
    EXPECT_TRUE(fs::is_regular_file(StandaloneCookScenePath(Root, doc)));
}

TEST_F(CompiledViewLookupTest, ACookedSceneLoadsIntoAnEditorRegistry)
{
    // The compiled view reads the binary .smap the cook wrote; reading it as
    // JSON text, as it once did, failed on every cook.
    EditorDocument doc(Logging);
    doc.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
    doc.GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    doc.GetScene().CreateBrush(Vec3d{ 100, 0, 0 });
    const fs::path levelPath = Root / "levels/room.sscene";
    fs::create_directories(levelPath.parent_path());
    ASSERT_TRUE(doc.SaveAs(levelPath.generic_string()));
    // The editor always holds an asset system, and the cell meshes this cook
    // wrote must resolve through it without a rescan.
    RuntimeAssets assets(Logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{});
    ListAndMount(Root, assets, Logging);
    const DocumentCookResult cooked = CookDocument(levelPath, Root, 16.0, &Logging, &assets);
    ASSERT_TRUE(cooked.Success) << cooked.Error;

    SmapContents contents;
    SmapError readError;
    ASSERT_TRUE(ReadSmap(ReadBytes(cooked.CookedScenePath), EditorSceneSerializers(), contents, &readError))
        << readError.Message;
    Registry registry;
    InitializeSceneRegistry(registry, assets.Assets.Stores());
    SceneSerializationContext context(Logging, &assets.Assets);
    SceneLoadError loadError;
    ASSERT_TRUE(LoadSceneSmap(contents, registry, EditorSceneSerializers(), context, &loadError))
        << loadError.Message;
    for (const AssetSystem::LoadFailure& failure : assets.Assets.LoadFailures())
        ADD_FAILURE() << failure.Path << ": " << failure.Reason;

    std::size_t cells = 0;
    registry.Components.ForEachComponent<StaticMeshComponent>(
        [&](EntityId entity, const StaticMeshComponent&)
        {
            ++cells;
            EXPECT_NE(registry.Components.TryGet<LocalTransform>(entity), nullptr);
        });
    EXPECT_EQ(cells, cooked.CellCount);
    EXPECT_EQ(registry.Components.GetAliveEntities().size(), contents.Entities.size());
}

TEST_F(CompiledViewLookupTest, FindsEachZoneSceneAWorldCookPublished)
{
    WorldDocument world(Logging);
    world.NewWorld("TestWorld");
    const ZoneId first = world.Manifest().Zones[0].Id;
    const ZoneId second = world.AddZone(world.Manifest().Graphs[0].Id, "Second");
    ASSERT_TRUE(world.SetZoneBounds(second, Aabb3d::FromMinMax(Vec3d{ 24, 0, -5 }, Vec3d{ 40, 4, 5 })));
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    ASSERT_TRUE(world.SetFocusZone(second));
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 32, 0, 0 });
    ASSERT_TRUE(world.SaveWorldAs((Root / "test.sworld").string()));

    EXPECT_TRUE(WorldCookScenePath(Root, "test", first, Logging).empty()) << "nothing is cooked yet";

    const WorldCookResult cooked = CookWorld(world, Root, 16.0, Logging, nullptr);
    ASSERT_TRUE(cooked.Success) << cooked.Error;

    const fs::path firstScene = WorldCookScenePath(Root, "test", first, Logging);
    const fs::path secondScene = WorldCookScenePath(Root, "test", second, Logging);
    EXPECT_TRUE(fs::is_regular_file(firstScene)) << firstScene;
    EXPECT_TRUE(fs::is_regular_file(secondScene)) << secondScene;
    EXPECT_NE(firstScene, secondScene);
    EXPECT_TRUE(WorldCookScenePath(Root, "other", first, Logging).empty());
}
