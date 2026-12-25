// A prefab is an ordinary scene document that happens to live outside
// levels/: the cook publishes it under its own directory
// (.cooked/prefabs/<stem>.smap), its baked artifacts land beside it, and the
// content-hash cache behaves exactly as it does for a level -- including a
// nested placed source defeating the hit.

#include "brush/BrushOps.h"
#include "document/BrushComponents.h"
#include "cook/CookStepCache.h"
#include "cook/CookedLeftovers.h"
#include "cook/DocumentCook.h"
#include "cook/DocumentRecook.h"
#include "document/EditorDocument.h"
#include "document/DocumentSerialization.h"
#include "cook/PublishedCook.h"
#include "cook/WorldCook.h"
#include "document/WorldDocument.h"
#include "CookedSmapReaders.h"

#include <assets/cook/CookedCache.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/json/JsonValue.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <project/ProjectFiles.h>
#include <render/PointLightComponent.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/ComponentSerializer.h>

#include "../support/ReadBytes.h"
#include "../support/CookedContent.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    namespace fs = std::filesystem;

    class PrefabCookTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { RegisterDocumentSerializers(); }

        void SetUp() override
        {
            Root = fs::temp_directory_path()
                / ("sencha_prefabcook_"
                   + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
            fs::remove_all(Root);
            fs::create_directories(Root);
            WriteFile("materials/dev/gray.smat", "{}");
        }
        void TearDown() override
        {
            std::error_code ec;
            fs::remove_all(Root, ec);
        }

        void WriteFile(const std::string& rel, std::string_view contents)
        {
            const fs::path p = Root / rel;
            fs::create_directories(p.parent_path());
            std::ofstream(p, std::ios::trunc) << contents;
        }

        [[nodiscard]] AssetId StatedOrPathId(const std::string& rel) const
        {
            return ReadStatedId(Root / rel).value_or(AssetIdOfPath("asset://" + rel));
        }

        fs::path AuthorPrefab(const std::string& rel, Vec3d lightPosition)
        {
            EditorDocument doc(Logging);
            doc.SetContentRoots({ Root });
            const EntityId light = doc.GetScene().CreateEntity(lightPosition);
            PointLightComponent lamp{};
            lamp.Intensity = 7.0f;
            doc.GetScene().GetRegistry().Components.AddComponent(light, lamp);
            const fs::path path = Root / rel;
            fs::create_directories(path.parent_path());
            EXPECT_TRUE(doc.SaveAs(path.generic_string()));
            return path;
        }

        void AuthorHallOfTwoBrushesAndABulb()
        {
            EditorDocument hall(Logging);
            hall.SetContentRoots({ Root });
            hall.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
            hall.GetScene().CreateBrush(Vec3d{ 4, 0, 4 });
            hall.GetScene().CreateBrush(Vec3d{ 100, 0, 4 });
            ASSERT_TRUE(hall.PlaceSceneInstance("asset://prefabs/bulb.sscene", Transform3f::Identity(), {}, nullptr).IsValid());
            fs::create_directories(Root / "levels");
            ASSERT_TRUE(hall.SaveAs((Root / "levels/hall.sscene").generic_string()));
        }

        fs::path Root;
        LoggingProvider Logging;
    };
}

TEST_F(PrefabCookTest, APrefabCooksUnderItsOwnDirectory)
{
    const fs::path prefab = AuthorPrefab("prefabs/lamp.sscene", Vec3d{ 0, 2, 0 });

    const DocumentCookResult result = CookDocument(prefab, Root);
    ASSERT_TRUE(result.Success) << result.Error;
    EXPECT_TRUE(fs::exists(Root / ".cooked/prefabs/lamp.smap"));
    EXPECT_FALSE(fs::exists(Root / ".cooked/levels/lamp.smap"));

    // The cooked scene still carries the runtime component.
    const SmapContents cooked = ReadCookedScene(Root / ".cooked/prefabs/lamp.smap");
    EXPECT_TRUE(FindFirstCookedComponent(cooked, "PointLight").has_value());
}

TEST_F(PrefabCookTest, SameStemLevelAndPrefabDoNotClobber)
{
    const fs::path prefab = AuthorPrefab("prefabs/foo.sscene", Vec3d{ 0, 2, 0 });
    const fs::path level = AuthorPrefab("levels/foo.sscene", Vec3d{ 5, 1, 0 });

    ASSERT_TRUE(CookDocument(prefab, Root).Success);
    ASSERT_TRUE(CookDocument(level, Root).Success);
    EXPECT_TRUE(fs::exists(Root / ".cooked/prefabs/foo.smap"));
    EXPECT_TRUE(fs::exists(Root / ".cooked/levels/foo.smap"));
}

TEST_F(PrefabCookTest, RecookHitsTheCacheUntilANestedSourceChanges)
{
    (void)AuthorPrefab("prefabs/bulb.sscene", Vec3d{ 0, 1, 0 });

    // A prefab that places another prefab: the flattened composition is what
    // cooks, so the placed source is part of the cook's identity.
    EditorDocument host(Logging);
    host.SetContentRoots({ Root });
    const SceneInstanceId placed = host.PlaceSceneInstance(
        "asset://prefabs/bulb.sscene", Transform3f::Identity(), {}, nullptr);
    ASSERT_TRUE(placed.IsValid());
    const fs::path hostPath = Root / "prefabs/fixture.sscene";
    fs::create_directories(hostPath.parent_path());
    ASSERT_TRUE(host.SaveAs(hostPath.generic_string()));

    ASSERT_TRUE(CookDocument(hostPath, Root).Success);
    const DocumentCookResult hit = CookDocument(hostPath, Root);
    ASSERT_TRUE(hit.Success);
    EXPECT_TRUE(hit.CacheHit);

    // Rewrite the nested source in place; the flattened scene changes, so the
    // hit must be defeated.
    std::string bulb;
    {
        std::ifstream in(Root / "prefabs/bulb.sscene");
        std::ostringstream buffer;
        buffer << in.rdbuf();
        bulb = buffer.str();
    }
    const std::size_t at = bulb.find("intensity: 7");
    ASSERT_NE(at, std::string::npos);
    bulb.replace(at, sizeof("intensity: 7") - 1, "intensity: 9");
    WriteFile("prefabs/bulb.sscene", bulb);

    const DocumentCookResult recook = CookDocument(hostPath, Root);
    ASSERT_TRUE(recook.Success);
    EXPECT_FALSE(recook.CacheHit);
    const SmapContents cooked =
        ReadCookedScene(Root / ".cooked/prefabs/fixture.smap");
    const std::optional<JsonValue> lamp =
        FindFirstCookedComponent(cooked, "PointLight");
    ASSERT_TRUE(lamp.has_value());
    const JsonValue* intensity = lamp->Find("intensity");
    ASSERT_NE(intensity, nullptr);
    EXPECT_EQ(intensity->AsNumber(), 9.0);
}

namespace
{
    std::string ReadText(const fs::path& path)
    {
        std::ifstream in(path);
        std::ostringstream buffer;
        buffer << in.rdbuf();
        return buffer.str();
    }

    std::optional<double> CookedIntensity(const fs::path& smap)
    {
        const std::optional<JsonValue> lamp = FindFirstCookedComponent(ReadCookedScene(smap), "PointLight");
        const JsonValue* intensity = lamp ? lamp->Find("intensity") : nullptr;
        return intensity != nullptr ? std::optional<double>(intensity->AsNumber()) : std::nullopt;
    }

    std::ptrdiff_t CookedMeshes(const fs::path& smap)
    {
        const SmapContents cooked = ReadCookedScene(smap);
        return std::ranges::count_if(cooked.Entities, [](const SmapEntityRecord& entity) {
            return FindCookedComponent(entity, "StaticMesh") != nullptr;
        });
    }

    // Makes one mesh of the hall's two brushes, where the built-in profiles make two.
    CookProfile WithLargeCells(std::string_view builtIn, std::string id)
    {
        CookProfile profile = *std::ranges::find(BuiltInCookProfiles(), builtIn, &CookProfile::Id);
        profile.Id = std::move(id);
        profile.Bake.CellSize = 1024.0;
        return profile;
    }

    CookProfile KeepingCollision(CookProfile profile)
    {
        for (CookOutputPolicy& output : profile.OutputPolicies)
            if (output.Family == CookOutputFamilies::Collision)
                output.Disposition = CookOutputDisposition::Preserve;
        return profile;
    }
}

TEST_F(PrefabCookTest, ADerivedPrefabCooksComposedAndRecooksWhenItsBaseIsSaved)
{
    (void)AuthorPrefab("prefabs/bulb.sscene", Vec3d{ 0, 1, 0 });
    const std::string base = ReadText(Root / "prefabs/bulb.sscene");
    WriteFile("prefabs/bright_bulb.sscene", "{ format_version: 3, extends: 'asset://prefabs/bulb.sscene', entities: [] }");

    const DocumentCookResult cooked = CookDocument(Root / "prefabs/bright_bulb.sscene", Root);
    ASSERT_TRUE(cooked.Success) << cooked.Error;
    EXPECT_EQ(CookedIntensity(Root / ".cooked/prefabs/bright_bulb.smap"), 7.0);

    CookedCacheIndex index;
    ASSERT_TRUE(CookedCacheIndex::LoadFromFile((Root / ".cooked/index.json").generic_string(), index));
    const CookedSourceEntry* entry = index.Find("prefabs/bright_bulb.sscene", "prefabs/bright_bulb");
    ASSERT_NE(entry, nullptr);
    ASSERT_EQ(entry->AdditionalSources.size(), 1u);
    EXPECT_EQ(entry->AdditionalSources[0].RelPath, "prefabs/bulb.sscene");

    std::string brighter = base;
    const std::size_t at = brighter.find("intensity: 7");
    ASSERT_NE(at, std::string::npos);
    brighter.replace(at, sizeof("intensity: 7") - 1, "intensity: 11");
    WriteFile("prefabs/bulb.sscene", brighter);
    const std::string saved[] = { std::string("asset://prefabs/bulb.sscene") };
    const std::vector<std::string> recooked = RecookComposedDependents(saved, { &Root, 1 }, Root, BuiltInCookProfiles(), kFullCookProfileId, Logging);
    EXPECT_EQ(recooked, std::vector<std::string>{ "prefabs/bright_bulb.sscene" });
    EXPECT_EQ(CookedIntensity(Root / ".cooked/prefabs/bright_bulb.smap"), 11.0);
}

TEST_F(PrefabCookTest, ASceneCookedBothWaysIsRecookedByItselfOnceWhenItsBaseIsSaved)
{
    (void)AuthorPrefab("prefabs/bulb.sscene", Vec3d{ 0, 1, 0 });
    WriteFile("levels/hall.sscene", "{ format_version: 3, extends: 'asset://prefabs/bulb.sscene', entities: [] }");
    ASSERT_TRUE(CookDocument(Root / "levels/hall.sscene", Root).Success);
    ASSERT_TRUE(CookDocument(Root / "levels/hall.sscene", Root, nullptr, nullptr,
                             { .OutputNamespace = "_world-generations/world/1" }).Success);

    const std::string saved[] = { std::string("asset://prefabs/bulb.sscene") };
    EXPECT_EQ(RecookComposedDependents(saved, { &Root, 1 }, Root, BuiltInCookProfiles(), kFullCookProfileId, Logging), std::vector<std::string>{ "levels/hall.sscene" });
}

TEST_F(PrefabCookTest, ASceneCookedUnderAnotherNameIsRecookedUnderIt)
{
    (void)AuthorPrefab("prefabs/bulb.sscene", Vec3d{ 0, 1, 0 });
    WriteFile("levels/hall.sscene", "{ format_version: 3, extends: 'asset://prefabs/bulb.sscene', entities: [] }");
    EditorDocument hall(Logging);
    ASSERT_TRUE(LoadDocumentForCook(hall, Root / "levels/hall.sscene", { &Root, 1 }, nullptr));
    ASSERT_TRUE(CookDocument(hall, "night_hall", Root, Logging).Success);

    std::string brighter = ReadText(Root / "prefabs/bulb.sscene");
    const std::string_view was = "intensity: 7";
    brighter.replace(brighter.find(was), was.size(), "intensity: 11");
    WriteFile("prefabs/bulb.sscene", brighter);
    const std::string saved[] = { std::string("asset://prefabs/bulb.sscene") };
    EXPECT_EQ(RecookComposedDependents(saved, { &Root, 1 }, Root, BuiltInCookProfiles(), kFullCookProfileId, Logging),
              std::vector<std::string>{ "levels/hall.sscene" });
    EXPECT_EQ(CookedIntensity(Root / ".cooked/levels/night_hall.smap"), 11.0);
    EXPECT_FALSE(fs::exists(Root / ".cooked/levels/hall.smap"));
}

TEST_F(PrefabCookTest, ARecookKeepsToTheProfileTheSceneWasLastCookedWith)
{
    (void)AuthorPrefab("prefabs/bulb.sscene", Vec3d{ 0, 1, 0 });
    const std::string bulb = ReadText(Root / "prefabs/bulb.sscene");
    AuthorHallOfTwoBrushesAndABulb();

    std::vector<CookProfile> profiles{ BuiltInCookProfiles().front(), WithLargeCells("full", "large_cells"),
                                       WithLargeCells("lighting_only", "large_cells_lighting") };
    profiles.push_back(KeepingCollision(WithLargeCells("full", "large_cells_keeping_collision")));
    const std::string saved[] = { std::string("asset://prefabs/bulb.sscene") };
    int intensity = 7;
    for (const CookProfile& profile : profiles)
    {
        SCOPED_TRACE(profile.Id);
        const std::ptrdiff_t meshes = profile.Bake.CellSize == 1024.0 ? 1 : 2;
        ASSERT_TRUE(CookDocument(Root / "levels/hall.sscene", Root, nullptr, nullptr, { .Profile = &profiles[0] }).Success);
        ASSERT_TRUE(CookDocument(Root / "levels/hall.sscene", Root, nullptr, nullptr, { .Profile = &profile }).Success);
        for (int save = 0; save < 2; ++save)
        {
            std::string changed = bulb;
            const std::string_view was = "intensity: 7";
            changed.replace(changed.find(was), was.size(), "intensity: " + std::to_string(++intensity));
            WriteFile("prefabs/bulb.sscene", changed);
            ASSERT_EQ(RecookComposedDependents(saved, { &Root, 1 }, Root, profiles, "large_cells", Logging).size(), 1u);
            EXPECT_EQ(CookedIntensity(Root / ".cooked/levels/hall.smap"), static_cast<double>(intensity));
            EXPECT_EQ(CookedMeshes(Root / ".cooked/levels/hall.smap"), meshes);
        }
    }
}

TEST_F(PrefabCookTest, ARecookRemakesCollisionItsProfileKeeps)
{
    EditorDocument step(Logging);
    step.SetContentRoots({ Root });
    step.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
    step.GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    fs::create_directories(Root / "prefabs");
    ASSERT_TRUE(step.SaveAs((Root / "prefabs/step.sscene").generic_string()));
    WriteFile("levels/hall.sscene", "{ format_version: 3, extends: 'asset://prefabs/step.sscene', entities: [] }");
    const CookProfile keeping = KeepingCollision(WithLargeCells("full", "keeping_collision"));
    ASSERT_TRUE(CookDocument(Root / "levels/hall.sscene", Root).Success);
    ASSERT_TRUE(CookDocument(Root / "levels/hall.sscene", Root, nullptr, nullptr, { .Profile = &keeping }).Success);
    const fs::path collision = Root / ".cooked/levels/hall/collision.scol";
    const std::string before = ReadText(collision);
    ASSERT_FALSE(before.empty());

    step.GetScene().CreateBrush(Vec3d{ 20, 0, 0 });
    ASSERT_TRUE(step.SaveAs((Root / "prefabs/step.sscene").generic_string()));
    const std::string saved[] = { std::string("asset://prefabs/step.sscene") };
    ASSERT_EQ(RecookComposedDependents(saved, { &Root, 1 }, Root, { &keeping, 1 }, kFullCookProfileId, Logging).size(), 1u);
    EXPECT_NE(ReadText(collision), before);
}

TEST_F(PrefabCookTest, ARecookWhoseProfileIsGoneUsesTheProjectsDefault)
{
    (void)AuthorPrefab("prefabs/bulb.sscene", Vec3d{ 0, 1, 0 });
    AuthorHallOfTwoBrushesAndABulb();
    CookProfile deleted = BuiltInCookProfiles().front();
    deleted.Id = "deleted";
    ASSERT_TRUE(CookDocument(Root / "levels/hall.sscene", Root, nullptr, nullptr, { .Profile = &deleted }).Success);
    ASSERT_EQ(CookedMeshes(Root / ".cooked/levels/hall.smap"), 2);

    (void)AuthorPrefab("prefabs/bulb.sscene", Vec3d{ 0, 3, 0 });
    const std::vector<CookProfile> profiles{ BuiltInCookProfiles().front(), WithLargeCells("full", "large_cells") };
    const std::string saved[] = { std::string("asset://prefabs/bulb.sscene") };
    ASSERT_EQ(RecookComposedDependents(saved, { &Root, 1 }, Root, profiles, "large_cells", Logging).size(), 1u);
    EXPECT_EQ(CookedMeshes(Root / ".cooked/levels/hall.smap"), 1);
}

TEST_F(PrefabCookTest, AMovedPrefabTakesItsIdFromWhereItWas)
{
    constexpr std::string_view kBulb = "{ format_version: 3, id: '00000000000a11ce', entities: [ "
                                       "{ id: '00000000000000b1', components: { PointLight: { intensity: 7 } } } ] }";
    WriteFile("prefabs/bulb.sscene", kBulb);
    ASSERT_TRUE(CookDocument(Root / "prefabs/bulb.sscene", Root).Success);
    fs::create_directories(Root / "prefabs/lamps");
    fs::rename(Root / "prefabs/bulb.sscene", Root / "prefabs/lamps/bulb.sscene");
    ASSERT_TRUE(CookDocument(Root / "prefabs/lamps/bulb.sscene", Root).Success);
    EXPECT_FALSE(fs::exists(Root / ".cooked/prefabs/bulb.smap"));

    RuntimeAssets assets(Logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{});
    ListAndMount(Root, assets, Logging);
    const AssetRecord* named = assets.Registry.FindById(AssetId{ 0xa11ce });
    ASSERT_NE(named, nullptr);
    EXPECT_EQ(named->Path, "asset://prefabs/lamps/bulb.smap");
}

TEST_F(PrefabCookTest, ASceneInASecondContentRootGoesByTheIdItStates)
{
    const fs::path shared = Root / "shared";
    WriteFile("shared/prefabs/bulb.sscene", "{ format_version: 3, id: '00000000000a11ce', entities: [ "
                                            "{ id: '00000000000000b1', components: { PointLight: { intensity: 7 } } } ] }");
    EditorDocument doc(Logging);
    doc.SetContentRoots({ Root / "assets", shared });
    ASSERT_TRUE(doc.Load((shared / "prefabs/bulb.sscene").generic_string()));
    fs::create_directories(Root / "assets");
    ASSERT_TRUE(CookDocument(doc, "bulb", Root / "assets", Logging, nullptr, {}).Success);

    CookedCacheIndex index;
    ASSERT_TRUE(CookedCacheIndex::LoadFromFile((Root / "assets/.cooked/index.json").generic_string(), index));
    const CookedSourceEntry* entry = index.Find("prefabs/bulb.sscene", "prefabs/bulb");
    ASSERT_NE(entry, nullptr);
    EXPECT_EQ(entry->SourceId, AssetId{ 0xa11ce });
}

TEST_F(PrefabCookTest, AWorldInASecondContentRootIsStillThereWhenTheProjectOpens)
{
    const std::vector<fs::path> roots{ Root / "assets", Root / "shared" };
    WriteFile("assets/materials/dev/gray.smat", "{}");
    fs::create_directories(roots[1] / "worlds");
    WorldDocument world(Logging, WorldDocument::UserState::Ignored);
    world.SetContentRoots(roots);
    world.NewWorld("Hub");
    world.FocusDocument().GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    ASSERT_TRUE(world.SaveWorldAs((roots[1] / "worlds/hub.sworld").string()));
    const WorldCookResult cooked = CookWorld(world, roots[0], Logging, nullptr);
    ASSERT_TRUE(cooked.Success) << cooked.Error;

    const auto cookedSources = [&] {
        CookedCacheIndex index;
        EXPECT_TRUE(CookedCacheIndex::LoadFromFile((roots[0] / ".cooked/index.json").generic_string(), index));
        std::set<std::string> sources;
        for (const auto& [key, entry] : index.Entries())
            sources.insert(key.Source);
        return sources;
    };
    const std::string zone = "worlds/" + world.Manifest().Zones[0].SceneRef;
    ASSERT_TRUE(cookedSources().contains(zone));
    const std::vector<FileLock> held = ClearAndHoldCookedFolders(roots, Logging.GetLogger<PrefabCookTest>());
    EXPECT_TRUE(cookedSources().contains(zone));
    EXPECT_TRUE(fs::exists(CookStateFolder(roots[0], zone)));
}

TEST_F(PrefabCookTest, ASceneBuiltOnOneInASecondContentRootIsRecookedWhenThatIsSaved)
{
    const std::vector<fs::path> roots{ Root / "assets", Root / "shared" };
    WriteFile("shared/prefabs/bulb.sscene", "{ format_version: 3, entities: [ "
                                            "{ id: '00000000000000b1', components: { PointLight: { intensity: 7 } } } ] }");
    WriteFile("assets/prefabs/lamp.sscene", "{ format_version: 3, extends: 'asset://prefabs/bulb.sscene', entities: [] }");
    EditorDocument lamp(Logging);
    ASSERT_TRUE(LoadDocumentForCook(lamp, roots[0] / "prefabs/lamp.sscene", roots, nullptr));
    ASSERT_TRUE(CookDocument(lamp, "lamp", roots[0], Logging).Success);

    WriteFile("shared/prefabs/bulb.sscene", "{ format_version: 3, entities: [ "
                                            "{ id: '00000000000000b1', components: { PointLight: { intensity: 11 } } } ] }");
    const std::string saved[] = { std::string("asset://prefabs/bulb.sscene") };
    EXPECT_EQ(RecookComposedDependents(saved, roots, roots[0], BuiltInCookProfiles(), kFullCookProfileId, Logging),
              std::vector<std::string>{ "prefabs/lamp.sscene" });
    EXPECT_EQ(CookedIntensity(roots[0] / ".cooked/prefabs/lamp.smap"), 11.0);
}

TEST_F(PrefabCookTest, APrefabInALinkedFolderIsCookedUnderTheNameContentGivesIt)
{
    const fs::path library = fs::path(Root.string() + "_library");
    fs::create_directories(library);
    std::error_code linked;
    fs::create_directory_symlink(library, Root / "prefabs", linked);
    if (linked)
        GTEST_SKIP() << "this system makes no links: " << linked.message();
    const fs::path bolt = AuthorPrefab("prefabs/bolt.sscene", Vec3d{ 0, 1, 0 });
    ASSERT_TRUE(CookDocument(bolt, Root).Success);

    EditorDocument opened(Logging);
    ASSERT_TRUE(LoadDocumentForCook(opened, bolt, { &Root, 1 }, nullptr));
    EXPECT_EQ(DocumentCookSource(opened, "bolt"), "prefabs/bolt.sscene");
    const std::vector<FileLock> held = ClearAndHoldCookedFolders({ &Root, 1 }, Logging.GetLogger<PrefabCookTest>());
    EXPECT_TRUE(fs::exists(Root / ".cooked/prefabs/bolt.smap"));
    fs::remove_all(library);
}

TEST_F(PrefabCookTest, ASceneCookedOnlyForAWorldIsLeftToTheWorldWhenItsBaseIsSaved)
{
    (void)AuthorPrefab("prefabs/bulb.sscene", Vec3d{ 0, 1, 0 });
    WriteFile("levels/hall.sscene", "{ format_version: 3, extends: 'asset://prefabs/bulb.sscene', entities: [] }");
    const DocumentCookResult zone = CookDocument(Root / "levels/hall.sscene", Root, nullptr, nullptr,
                                                 { .OutputNamespace = "_world-generations/world/1" });
    ASSERT_TRUE(zone.Success) << zone.Error;

    const std::string saved[] = { std::string("asset://prefabs/bulb.sscene") };
    EXPECT_TRUE(RecookComposedDependents(saved, { &Root, 1 }, Root, BuiltInCookProfiles(), kFullCookProfileId, Logging).empty());
    EXPECT_FALSE(fs::exists(Root / ".cooked/levels/hall.smap"));
}

TEST_F(PrefabCookTest, AnAbstractPrefabIsNotCooked)
{
    WriteFile("prefabs/fragments/glow.sscene",
              "{ format_version: 3, abstract: true, entities: [ { id: '00000000000000f1', components: {} } ] }");
    const DocumentCookResult refused = CookDocument(Root / "prefabs/fragments/glow.sscene", Root);
    EXPECT_FALSE(refused.Success);
    EXPECT_NE(refused.Error.find("abstract"), std::string::npos) << refused.Error;
    EXPECT_FALSE(fs::exists(Root / ".cooked/prefabs/fragments/glow.smap"));
}

namespace
{
    constexpr std::string_view kHumanoid = R"({ format_version: 3, entities: [
        { id: '00000000000000a1', components: {
            Transform: { local: { position: [0, 0, 0], rotation: [0, 0, 0, 1], scale: [1, 1, 1] } },
            LookOrientation: { yaw: 0 },
            PointLight: { intensity: 5, range: 3 } } },
        { id: '00000000000000a2', parent: '00000000000000a1', components: {
            Transform: { local: { position: [0, 1, 0], rotation: [0, 0, 0, 1], scale: [1, 1, 1] } } } } ] })";

    const JsonValue* RootComponent(const SmapContents& cooked, std::string_view name)
    {
        for (const SmapEntityRecord& record : cooked.Entities)
            if (record.Parent == SmapEntityRecord{}.Parent)
                return FindCookedComponent(record, name);
        return nullptr;
    }
}

TEST_F(PrefabCookTest, AGuardChainCooksFlatAndRecordsItsSources)
{
    WriteFile("prefabs/actors/humanoid.sscene", kHumanoid);
    WriteFile("prefabs/fragments/alertable.sscene",
              "{ format_version: 3, abstract: true, entities: [ { id: '00000000000000f1', components: { AimFacing: {} } } ] }");
    WriteFile("prefabs/fragments/combat_training.sscene",
              "{ format_version: 3, abstract: true, entities: [ { id: '00000000000000f2', components: "
              "{ LookOrientation: { yaw: 1.5 } } } ] }");
    WriteFile("prefabs/actors/guard.sscene",
              "{ format_version: 3, extends: 'asset://prefabs/actors/humanoid.sscene', includes: [ "
              "{ fragment: 'asset://prefabs/fragments/alertable.sscene' }, "
              "{ fragment: 'asset://prefabs/fragments/combat_training.sscene' } ], entities: [] }");
    WriteFile("prefabs/actors/elite_guard.sscene",
              "{ format_version: 3, extends: 'asset://prefabs/actors/guard.sscene', entities: [], "
              "patch: { '00000000000000a1': { PointLight: { intensity: 9 } } } }");

    const DocumentCookResult cooked = CookDocument(Root / "prefabs/actors/elite_guard.sscene", Root);
    ASSERT_TRUE(cooked.Success) << cooked.Error;
    const SmapContents scene = ReadCookedScene(Root / ".cooked/prefabs/actors/elite_guard.smap");
    EXPECT_EQ(CountRootRecords(scene), 1u) << "one root: spawnable as a prefab";
    EXPECT_EQ(scene.Entities.size(), 2u);
    ASSERT_NE(RootComponent(scene, "AimFacing"), nullptr) << "a fragment's component";
    const JsonValue* look = RootComponent(scene, "LookOrientation");
    ASSERT_NE(look, nullptr);
    EXPECT_FLOAT_EQ(static_cast<float>(look->Find("yaw")->AsNumber()), 1.5f) << "the other fragment's value";
    const JsonValue* light = RootComponent(scene, "PointLight");
    ASSERT_NE(light, nullptr);
    EXPECT_EQ(light->Find("intensity")->AsNumber(), 9.0) << "the elite guard's own patch";
    EXPECT_EQ(light->Find("range")->AsNumber(), 3.0) << "the humanoid's value, through the guard";
    EXPECT_EQ(RootComponent(scene, "scene_instance"), nullptr) << "inherited entities are the prefab's own";

    CookedCacheIndex index;
    ASSERT_TRUE(CookedCacheIndex::LoadFromFile((Root / ".cooked/index.json").generic_string(), index));
    const CookedSourceEntry* entry = index.Find("prefabs/actors/elite_guard.sscene", "prefabs/actors/elite_guard");
    ASSERT_NE(entry, nullptr);
    EXPECT_EQ(entry->AdditionalSources.size(), 4u) << "the guard, the humanoid, and both fragments";
}

namespace
{
    class ReshapedPointLightSerializer final : public ComponentSerializer<PointLightComponent>
    {
    public:
        ReshapedPointLightSerializer()
        {
            const std::span<const RuntimeField> fields = ComponentSerializer<PointLightComponent>::RuntimeFields();
            Fields.assign(fields.begin(), fields.end());
            Fields.front().Name += "_reshaped";
        }

        std::span<const RuntimeField> RuntimeFields() const override { return Fields; }

    private:
        std::vector<RuntimeField> Fields;
    };

    class ReshapedPointLightSchema
    {
    public:
        ReshapedPointLightSchema() { Swap(std::make_unique<ReshapedPointLightSerializer>()); }
        ~ReshapedPointLightSchema() { Swap(std::make_unique<ComponentSerializer<PointLightComponent>>()); }
        ReshapedPointLightSchema(const ReshapedPointLightSchema&) = delete;
        ReshapedPointLightSchema& operator=(const ReshapedPointLightSchema&) = delete;

    private:
        static void Swap(std::unique_ptr<IComponentSerializer> serializer)
        {
            ComponentSerializerRegistry& serializers = EditorSceneSerializers();
            ASSERT_TRUE(serializers.Remove(serializer->TypeId()));
            ASSERT_EQ(serializers.Register(std::move(serializer)), ComponentSerializerRegistry::RegisterResult::Added);
        }
    };

    constexpr std::string_view kLaunchBindings = R"({ "type": "authored.bindings", "version": 1, "data": {
        "bindings": [ { "key": "fire", "verb": "test.fire",
            "arguments": { "projectile": { "asset": "asset://prefabs/bolt.smap" } } } ] } })";

    constexpr std::string_view kRange = R"({ format_version: 3, entities: [
        { id: '00000000000000b1', components: {
            Transform: { local: { position: [0, 0, 0], rotation: [0, 0, 0, 1], scale: [1, 1, 1] } },
            PointLight: { intensity: 5, range: 3 },
            responses: { bindings: { fire: { on: 'sensor.enter', sequence: { commands: [
                { verb: 'effect.apply', arguments: { target: { port: 'self' },
                    effect: { data: 'asset://data/launch.sdata' } } } ] } } } } } } ] })";

    bool WasCookedWithTodaysSchema(const fs::path& smap)
    {
        SmapContents contents;
        return ReadSmap(ReadBytes(smap), EditorSceneSerializers(), contents) && contents.SchemaWarnings.empty();
    }

    std::optional<double> ResidentIntensity(RuntimeAssets& assets, std::string_view path)
    {
        const SmapContents* contents = assets.Scenes.Get(assets.Scenes.Find(path));
        if (contents == nullptr)
            return std::nullopt;
        for (const SmapEntityRecord& record : contents->Entities)
            if (const JsonValue* light = FindCookedComponent(record, "PointLight"))
                return light->Find("intensity")->AsNumber();
        return std::nullopt;
    }
}

TEST_F(PrefabCookTest, ACachedLevelRecooksWhenAComponentSchemaChanges)
{
    const fs::path level = AuthorPrefab("levels/lamp_room.sscene", Vec3d{ 0, 2, 0 });
    ASSERT_TRUE(CookDocument(level, Root).Success);
    ASSERT_TRUE(CookDocument(level, Root).CacheHit);

    const ReshapedPointLightSchema reshaped;
    ASSERT_FALSE(WasCookedWithTodaysSchema(Root / ".cooked/levels/lamp_room.smap"));

    const DocumentCookResult recook = CookDocument(level, Root);
    ASSERT_TRUE(recook.Success) << recook.Error;
    EXPECT_FALSE(recook.CacheHit);
    EXPECT_TRUE(WasCookedWithTodaysSchema(Root / ".cooked/levels/lamp_room.smap"));
}

TEST_F(PrefabCookTest, ALevelAndThePrefabItUsesBothStaleCookInOneRun)
{
    const fs::path prefab = AuthorPrefab("prefabs/bolt.sscene", Vec3d{ 0, 1, 0 });
    WriteFile("data/launch.sdata", kLaunchBindings);
    WriteFile("levels/range.sscene", kRange);
    ASSERT_TRUE(CookDocument(prefab, Root).Success);
    {
        RuntimeAssets earlier(Logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{});
        ListAndMount(Root, earlier, Logging);
        ASSERT_TRUE(CookDocument(Root / "levels/range.sscene", Root, &Logging, &earlier).Success);
    }

    const ReshapedPointLightSchema reshaped;
    RuntimeAssets assets(Logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{});
    ListAndMount(Root, assets, Logging);

    const DocumentCookResult prefabCook = CookDocument(prefab, Root, &Logging, &assets);
    ASSERT_TRUE(prefabCook.Success) << prefabCook.Error;
    EXPECT_FALSE(prefabCook.CacheHit);
    const DocumentCookResult levelCook = CookDocument(Root / "levels/range.sscene", Root, &Logging, &assets);
    ASSERT_TRUE(levelCook.Success) << levelCook.Error;
    EXPECT_FALSE(levelCook.CacheHit);

    EXPECT_TRUE(WasCookedWithTodaysSchema(Root / ".cooked/prefabs/bolt.smap"));
    EXPECT_TRUE(WasCookedWithTodaysSchema(Root / ".cooked/levels/range.smap"));
    for (const AssetSystem::LoadFailure& failure : assets.Assets.LoadFailures())
        ADD_FAILURE() << failure.Path << ": " << failure.Reason;
    EXPECT_TRUE(assets.Assets.LoadLease("asset://data/launch.sdata", AssetType::Data).IsValid())
        << "the level's bindings load against the prefab this run cooked";
}

TEST_F(PrefabCookTest, APrefabRecookedInARunReplacesTheCopyTheRunHolds)
{
    const fs::path prefab = AuthorPrefab("prefabs/bolt.sscene", Vec3d{ 0, 1, 0 });
    RuntimeAssets assets(Logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{});
    ListAndMount(Root, assets, Logging);

    CookedCacheIndex index;
    index.Put({ .SourceRelPath = "textures/new.png", .InputFingerprint = 1,
                .Artifacts = { { "asset://textures/new.png", ".cooked/textures/new.stex", AssetType::Texture, 1 } } });
    ASSERT_TRUE(index.SaveToFile((Root / ".cooked/index.json").generic_string()));

    ASSERT_TRUE(CookDocument(prefab, Root, &Logging, &assets).Success);
    EXPECT_EQ(assets.Registry.FindByPath("asset://textures/new.png"), nullptr) << "a document's cook registers only what it published";
    const AssetLease held = assets.Assets.LoadLease("asset://prefabs/bolt.smap", AssetType::Scene);
    ASSERT_TRUE(held.IsValid()) << "a prefab cooked in this run is registered for it";
    EXPECT_EQ(ResidentIntensity(assets, "asset://prefabs/bolt.smap"), 7.0);
    EXPECT_EQ(assets.Registry.FindByPath("asset://prefabs/bolt.smap")->Id, StatedOrPathId("prefabs/bolt.sscene"));

    std::string brighter = ReadText(prefab);
    const std::size_t at = brighter.find("intensity: 7");
    ASSERT_NE(at, std::string::npos);
    brighter.replace(at, sizeof("intensity: 7") - 1, "intensity: 9");
    WriteFile("prefabs/bolt.sscene", brighter);

    ASSERT_TRUE(CookDocument(prefab, Root, &Logging, &assets).Success);
    EXPECT_EQ(ResidentIntensity(assets, "asset://prefabs/bolt.smap"), 9.0);
}

// The editor reports a prefab that can never spawn from CookedTopEntities, read
// from the document; the game refuses it from CountRootRecords, read from the
// cooked scene. The two must count the same top.
class CookedTopParityTest : public PrefabCookTest
{
protected:
    void ExpectParity(EditorDocument& doc, const std::string& rel, std::size_t expected)
    {
        const fs::path path = Root / rel;
        fs::create_directories(path.parent_path());
        ASSERT_TRUE(doc.SaveAs(path.generic_string()));
        EditorDocument loaded(Logging);
        ASSERT_TRUE(LoadDocumentForCook(loaded, path, { &Root, 1 }, nullptr));
        const DocumentCookResult cooked = CookDocument(path, Root);
        ASSERT_TRUE(cooked.Success) << cooked.Error;
        const std::size_t roots = CountRootRecords(ReadCookedScene(cooked.CookedScenePath));
        EXPECT_EQ(CookedTopEntities(loaded).Count(), roots) << rel;
        EXPECT_EQ(roots, expected) << rel;
    }

    EditorDocument NewDocument()
    {
        EditorDocument doc(Logging);
        doc.SetContentRoots({ Root });
        return doc;
    }
};

TEST_F(CookedTopParityTest, ABrushCooksToOneCellAtTheTop)
{
    EditorDocument doc = NewDocument();
    (void)doc.GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    ExpectParity(doc, "prefabs/brush.sscene", 1);
}

TEST_F(CookedTopParityTest, ABrushNotVisibleInGameHasNoCellThoughItStillCollides)
{
    EditorDocument doc = NewDocument();
    const EntityId clip = doc.GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    BrushCookSettings settings;
    settings.VisibleInGame = false;
    settings.Collision = BrushCollision::AsDrawn;
    doc.GetScene().GetRegistry().Components.AddComponent(clip, settings);
    const EntityId light = doc.GetScene().CreateEntity(Vec3d{ 0, 0, 0 });
    doc.GetScene().GetRegistry().Components.AddComponent(light, PointLightComponent{});
    ExpectParity(doc, "prefabs/clip.sscene", 1);
}

TEST_F(CookedTopParityTest, AHiddenBrushHasNoCell)
{
    EditorDocument doc = NewDocument();
    doc.GetScene().SetEntityVisible(doc.GetScene().CreateBrush(Vec3d{ 0, 0, 0 }), false);
    const EntityId light = doc.GetScene().CreateEntity(Vec3d{ 0, 0, 0 });
    doc.GetScene().GetRegistry().Components.AddComponent(light, PointLightComponent{});
    ExpectParity(doc, "prefabs/hidden.sscene", 1);
}

TEST_F(CookedTopParityTest, ACutterBrushHasNoCell)
{
    EditorDocument doc = NewDocument();
    BrushModifier subtract;
    subtract.Params = SubtractModifier{};
    (void)doc.GetScene().CreateBrushFromMesh(Transform3f::Identity(), BrushOps::MakeBox({ 1, 1, 1 }), { subtract });
    const EntityId light = doc.GetScene().CreateEntity(Vec3d{ 0, 0, 0 });
    doc.GetScene().GetRegistry().Components.AddComponent(light, PointLightComponent{});
    ExpectParity(doc, "prefabs/cutter.sscene", 1);
}

TEST_F(CookedTopParityTest, ASensorVolumeIsAnEntityAtTheTopAndItsFacesACell)
{
    EditorDocument doc = NewDocument();
    const EntityId sensor = doc.GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    doc.GetScene().GetRegistry().Components.AddComponent(sensor, VolumeSensor{});
    const EntityId light = doc.GetScene().CreateEntity(Vec3d{ 0, 0, 0 });
    doc.GetScene().GetRegistry().Components.AddComponent(light, PointLightComponent{});
    ASSERT_TRUE(doc.GetScene().SetParent(light, sensor));
    ExpectParity(doc, "prefabs/sensor.sscene", 2);
}

TEST_F(CookedTopParityTest, ANestedInstanceStandsWhereItIsPlaced)
{
    AuthorPrefab("prefabs/inner.sscene", Vec3d{ 0, 1, 0 });
    EditorDocument doc = NewDocument();
    const EntityId root = doc.GetScene().CreateEntity(Vec3d{ 0, 0, 0 });
    doc.GetScene().GetRegistry().Components.AddComponent(root, PointLightComponent{});
    std::string error;
    ASSERT_TRUE(doc.PlaceSceneInstance("asset://prefabs/inner.sscene", Transform3f::Identity(), {}, &error).IsValid())
        << error;
    ExpectParity(doc, "prefabs/outer.sscene", 2);
}

TEST_F(CookedTopParityTest, AnEntityUnderABrushStandsBesideItsCell)
{
    EditorDocument doc = NewDocument();
    const EntityId brush = doc.GetScene().CreateBrush(Vec3d{ 0, 0, 0 });
    const EntityId light = doc.GetScene().CreateEntity(Vec3d{ 0, 0, 0 });
    doc.GetScene().GetRegistry().Components.AddComponent(light, PointLightComponent{});
    ASSERT_TRUE(doc.GetScene().SetParent(light, brush));
    ExpectParity(doc, "prefabs/under_brush.sscene", 2);
}
