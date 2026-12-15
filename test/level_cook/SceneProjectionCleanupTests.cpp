// What an instanced scene's brushes ask of the cleanup, projected into a level
// whose own cook settings and cleanup groups differ from the scene's.
// (docs/editor/level-design.md, "Cleanup and collision")

#include "authoring/CleanupGroupProperties.h"
#include "brush/BrushOps.h"
#include "document/BrushComponents.h"
#include "document/BrushCookInput.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/commands/DuplicateEntitiesCommand.h"
#include "document/commands/SceneInstanceCommands.h"
#include "scene_source/Json5Parser.h"
#include "scene_source/Json5Writer.h"

#include "selection/SelectionContext.h"
#include "selection/SelectionService.h"

#include <core/logging/LoggingProvider.h>
#include <world/identity/PersistentIdComponent.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace
{
    namespace fs = std::filesystem;

    constexpr std::uint64_t kProjectedBrush = 0x201;

    double Area(const CookBrushGeometry& brush)
    {
        double area = 0.0;
        for (const CookFace& face : brush.Faces)
            for (std::size_t i = 0; i + 2 < face.Triangles.size(); i += 3)
            {
                const Vec3d a = face.Triangles[i].Position;
                area += (face.Triangles[i + 1].Position - a).Cross(face.Triangles[i + 2].Position - a).Magnitude() * 0.5;
            }
        return area;
    }

    class SceneProjectionCleanupTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { RegisterDocumentSerializers(); }

        void SetUp() override
        {
            Root = fs::temp_directory_path()
                / ("sencha_projection_cleanup_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
            fs::remove_all(Root);
            fs::create_directories(Root / "props");
        }

        void TearDown() override
        {
            std::error_code ec;
            fs::remove_all(Root, ec);
        }

        static EntityId Box(EditorDocument& document, Vec3d center, const BrushCookSettings& settings)
        {
            const EntityId brush = document.GetScene().CreateBrushFromMesh(Transform3f::Translation(center),
                                                                           BrushOps::MakeBox({ 1, 1, 1 }));
            document.GetScene().GetRegistry().Components.AddComponent(brush, settings);
            return brush;
        }

        static BrushCookSettings InGroup(std::uint32_t id)
        {
            BrushCookSettings settings;
            settings.Cleanup = BrushCleanup::Group;
            settings.Group = CleanupGroupId{ id };
            return settings;
        }

        static CleanupGroups Listing(std::string name)
        {
            return CleanupGroups{ { CleanupGroup{ CleanupGroupId{ 1 }, std::move(name), false } } };
        }

        // props/set.sscene: one brush at the origin; returns its identity.
        PersistentEntityId AuthorSource(const BrushCookSettings& settings, CleanupGroups groups)
        {
            EditorDocument source(Logging);
            source.SetCleanupGroups(std::move(groups));
            const EntityId brush = Box(source, { 0, 0, 0 }, settings);
            EXPECT_TRUE(source.SaveAs((Root / "props/set.sscene").generic_string()));
            return IdOf(source, brush);
        }

        // `level` with one placement of props/set.sscene at the origin.
        EditorDocument Place(EditorDocument& level, PersistentEntityId sourceBrush)
        {
            std::optional<Json5Value> root = Json5Parse(level.ToSceneText());
            EXPECT_TRUE(root.has_value());
            const std::string instance = "[ { id: '00000000000000f0', source: 'asset://props/set.sscene', "
                                         "transform: { position: [0, 0, 0], rotation: [0, 0, 0, 1], scale: [1, 1, 1] }, "
                                         "entity_ids: { '"
                + PersistentEntityIdToString(sourceBrush) + "': '0000000000000201' } } ]";
            root->Members.emplace_back("instances", *Json5Parse(instance));
            return Load(Json5Write(*root));
        }

        EditorDocument Load(const std::string& text)
        {
            EditorDocument loaded(Logging);
            loaded.SetContentRoots({ Root });
            loaded.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/dev/gray.smat" });
            EXPECT_TRUE(loaded.LoadFromSceneText(text));
            return loaded;
        }

        static PersistentEntityId IdOf(const EditorDocument& document, EntityId entity)
        {
            return document.GetRegistry().Components.TryGet<PersistentIdComponent>(entity)->Id;
        }

        static const BrushCookSettings* SettingsOf(const EditorDocument& document, std::uint64_t id)
        {
            for (const EntityId entity : document.GetScene().GetAllEntities())
                if (IdOf(document, entity).Value == id)
                    return document.GetScene().GetRegistry().Components.TryGetIfRegistered<BrushCookSettings>(entity);
            return nullptr;
        }

        static BrushCookSettings* MutableSettingsOf(EditorDocument& document, std::uint64_t id)
        {
            for (const EntityId entity : document.GetScene().GetAllEntities())
                if (IdOf(document, entity).Value == id)
                    return document.GetScene().GetRegistry().Components.TryGet<BrushCookSettings>(entity);
            return nullptr;
        }

        // The brush settings of the one brush a document owns, not projects.
        static const BrushCookSettings* OwnedBrushSettings(const EditorDocument& document)
        {
            const BrushCookSettings* found = nullptr;
            for (const EntityId entity : document.GetScene().GetAllEntities())
                if (const BrushCookSettings* settings =
                        document.GetScene().GetRegistry().Components.TryGetIfRegistered<BrushCookSettings>(entity);
                    settings != nullptr && IdOf(document, entity).Value != kProjectedBrush)
                {
                    EXPECT_EQ(found, nullptr) << "one owned brush expected";
                    found = settings;
                }
            return found;
        }

        static std::string InstancesOf(const std::string& sceneText)
        {
            const std::optional<Json5Value> root = Json5Parse(sceneText);
            const Json5Value* instances = root.has_value() ? root->Find("instances") : nullptr;
            return instances != nullptr ? Json5Write(*instances) : std::string{};
        }

        static std::vector<CookBrushGeometry> Cook(EditorDocument& document)
        {
            document.GetScene().RefreshDerivedTransforms();
            const CookBrushCleanupInput cleanup{ {}, [](const AssetRef&) { return FaceSight{ true, false }; } };
            return CollectCookBrushes(document, nullptr, 45.0f, 0.25f, BrushEvaluationPolicy::Cook(), nullptr,
                                      &cleanup, nullptr)
                .Render;
        }

        LoggingProvider Logging;
        fs::path Root;
    };
}

TEST_F(SceneProjectionCleanupTest, AProjectedBrushCleansInItsScenesGroupNotTheLevelsGroupOfTheSameId)
{
    const PersistentEntityId brush = AuthorSource(InGroup(1), Listing("Props"));
    EditorDocument level(Logging);
    level.SetCleanupGroups(Listing("Walls"));
    const PersistentEntityId wall = IdOf(level, Box(level, { 1, 0, 0 }, InGroup(1)));
    EditorDocument host = Place(level, brush);

    const BrushCookSettings* projected = SettingsOf(host, kProjectedBrush);
    ASSERT_NE(projected, nullptr);
    ASSERT_EQ(projected->Cleanup, BrushCleanup::Group);
    ASSERT_NE(host.FindCleanupGroup(projected->Group), nullptr);
    EXPECT_EQ(host.FindCleanupGroup(projected->Group)->Name, "Props");
    ASSERT_NE(SettingsOf(host, wall.Value), nullptr);
    EXPECT_EQ(host.FindCleanupGroup(SettingsOf(host, wall.Value)->Group)->Name, "Walls");

    const std::vector<CookBrushGeometry> cooked = Cook(host);
    ASSERT_EQ(cooked.size(), 2u);
    EXPECT_NEAR(Area(cooked[0]) + Area(cooked[1]), 2 * 24.0, 1e-3) << "two groups never touch";
}

TEST_F(SceneProjectionCleanupTest, ProjectedBrushesAreNotCountedAgainstTheLevelsGroup)
{
    const PersistentEntityId brush = AuthorSource(InGroup(1), Listing("Props"));
    EditorDocument level(Logging);
    level.SetCleanupGroups(Listing("Walls"));
    Box(level, { 1, 0, 0 }, InGroup(1));
    const EditorDocument host = Place(level, brush);

    const PropertyNode rows = CleanupGroupProperties(host);
    ASSERT_EQ(rows.Children.size(), 1u);
    const auto users = std::ranges::find(rows.Children.front().Children, "cleanup_groups.g1.users", &PropertyNode::Key);
    ASSERT_NE(users, rows.Children.front().Children.end());
    EXPECT_EQ(users->Value, "1 brush");
}

TEST_F(SceneProjectionCleanupTest, AProjectedGroupIsNoOverrideAndKeepsItsNameThroughASave)
{
    const PersistentEntityId brush = AuthorSource(InGroup(1), Listing("Props"));
    EditorDocument level(Logging);
    level.SetCleanupGroups(Listing("Walls"));
    EditorDocument host = Place(level, brush);

    const std::string saved = host.ToSceneText();
    EXPECT_EQ(InstancesOf(saved).find("brush_cook"), std::string::npos) << InstancesOf(saved);

    const EditorDocument reloaded = Load(saved);
    const BrushCookSettings* projected = SettingsOf(reloaded, kProjectedBrush);
    ASSERT_NE(projected, nullptr);
    ASSERT_NE(reloaded.FindCleanupGroup(projected->Group), nullptr);
    EXPECT_EQ(reloaded.FindCleanupGroup(projected->Group)->Name, "Props");
}

TEST_F(SceneProjectionCleanupTest, AnOldDetailTagOnAnInstancedBrushLoadsAsDetailAndIsNoOverride)
{
    BrushCookSettings detail;
    detail.Cleanup = BrushCleanup::Detail;
    const PersistentEntityId brush = AuthorSource(detail, {});
    const fs::path path = Root / "props/set.sscene";
    std::ifstream in(path);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    std::optional<Json5Value> root = Json5Parse(text);
    ASSERT_TRUE(root.has_value());
    bool swapped = false;
    for (Json5Value& entity : root->FindMutable("entities")->Elements)
        if (Json5Value* components = entity.FindMutable("components"))
            for (Json5Value::Member& member : components->Members)
                if (member.first == "brush_cook")
                {
                    member = { "detail", Json5Value::MakeObject() };
                    swapped = true;
                }
    ASSERT_TRUE(swapped);
    std::ofstream(path, std::ios::trunc) << Json5Write(*root);

    EditorDocument level(Logging);
    EditorDocument host = Place(level, brush);
    const BrushCookSettings* projected = SettingsOf(host, kProjectedBrush);
    ASSERT_NE(projected, nullptr);
    EXPECT_EQ(projected->Cleanup, BrushCleanup::Detail);

    const std::string instances = InstancesOf(host.ToSceneText());
    EXPECT_EQ(instances.find("brush_cook"), std::string::npos) << instances;
    EXPECT_EQ(instances.find("detail"), std::string::npos) << instances;
}

TEST_F(SceneProjectionCleanupTest, ADuplicateOfAProjectedBrushLandsInTheLevelGroupOfItsGroupsName)
{
    const PersistentEntityId brush = AuthorSource(InGroup(1), Listing("Props"));
    EditorDocument level(Logging);
    level.SetCleanupGroups(Listing("Walls"));
    EditorDocument host = Place(level, brush);
    SelectionContext context;
    SelectionService selection{ context };
    const EntityId projected = host.GetScene().EntityWithPersistentId(PersistentEntityId{ kProjectedBrush });
    const Transform3f where = Transform3f::Translation({ 3, 0, 0 });

    DuplicateEntitiesCommand duplicate(std::span(&projected, 1), std::span(&where, 1), host.GetScene(), host, selection,
                                       DuplicateBranchPolicy::Subtree);
    duplicate.Execute();

    const EditorDocument reloaded = Load(host.ToSceneText());
    const BrushCookSettings* copy = OwnedBrushSettings(reloaded);
    ASSERT_NE(copy, nullptr);
    ASSERT_EQ(copy->Cleanup, BrushCleanup::Group);
    const CleanupGroup* group = reloaded.GetCleanupGroups().Find(copy->Group);
    ASSERT_NE(group, nullptr) << "the copy names a group the level lists";
    EXPECT_EQ(group->Name, "Props");
    EXPECT_FALSE(group->TrimsAgainstMain) << "the source group's trim setting travels with it";
    EXPECT_EQ(reloaded.GetCleanupGroups().Groups.size(), 2u);

    duplicate.Undo();
    EXPECT_EQ(host.GetCleanupGroups().Groups.size(), 1u) << "the listed group goes with the copy";
    duplicate.Execute();
    EXPECT_EQ(host.GetCleanupGroups().Groups.size(), 2u);
}

TEST_F(SceneProjectionCleanupTest, BreakingAnInstanceGivesItsBrushesLevelGroupsAndUndoTakesThemBack)
{
    const PersistentEntityId brush = AuthorSource(InGroup(1), Listing("Props"));
    EditorDocument level(Logging);
    level.SetCleanupGroups(Listing("Walls"));
    EditorDocument host = Place(level, brush);

    BreakSceneInstanceCommand sever(SceneInstanceId{ 0xf0 }, host);
    sever.Execute();

    const EditorDocument reloaded = Load(host.ToSceneText());
    const BrushCookSettings* severed = SettingsOf(reloaded, kProjectedBrush);
    ASSERT_NE(severed, nullptr);
    const CleanupGroup* group = reloaded.GetCleanupGroups().Find(severed->Group);
    ASSERT_NE(group, nullptr);
    EXPECT_EQ(group->Name, "Props");

    sever.Undo();
    EXPECT_EQ(host.GetCleanupGroups().Groups.size(), 1u);
    ASSERT_NE(SettingsOf(host, kProjectedBrush), nullptr);
    EXPECT_EQ(host.FindCleanupGroup(SettingsOf(host, kProjectedBrush)->Group)->Name, "Props");
}

TEST_F(SceneProjectionCleanupTest, AnImportedGroupIsNeverSavedOnABrushTheLevelOwns)
{
    const PersistentEntityId brush = AuthorSource(InGroup(1), Listing("Props"));
    EditorDocument level(Logging);
    EditorDocument host = Place(level, brush);
    const CleanupGroupId imported = SettingsOf(host, kProjectedBrush)->Group;
    ASSERT_TRUE(IsImportedCleanupGroup(imported));
    Box(host, { 4, 0, 0 }, InGroup(imported.Value));

    const EditorDocument reloaded = Load(host.ToSceneText());
    const BrushCookSettings* owned = OwnedBrushSettings(reloaded);
    ASSERT_NE(owned, nullptr);
    EXPECT_FALSE(IsImportedCleanupGroup(owned->Group));
}

TEST_F(SceneProjectionCleanupTest, AnOverrideToALevelGroupSharingTheSourceGroupsIdSurvivesASaveAndLoad)
{
    const PersistentEntityId brush = AuthorSource(InGroup(1), Listing("Props"));
    EditorDocument level(Logging);
    level.SetCleanupGroups(Listing("Walls")); // id 1, the id the source's "Props" has
    EditorDocument host = Place(level, brush);
    BrushCookSettings* projected = MutableSettingsOf(host, kProjectedBrush);
    ASSERT_NE(projected, nullptr);
    projected->Group = CleanupGroupId{ 1 };

    const std::string saved = host.ToSceneText();
    EXPECT_NE(InstancesOf(saved).find("brush_cook"), std::string::npos) << InstancesOf(saved);

    const EditorDocument reloaded = Load(saved);
    const BrushCookSettings* overridden = SettingsOf(reloaded, kProjectedBrush);
    ASSERT_NE(overridden, nullptr);
    ASSERT_NE(reloaded.FindCleanupGroup(overridden->Group), nullptr);
    EXPECT_EQ(reloaded.FindCleanupGroup(overridden->Group)->Name, "Walls");
}
