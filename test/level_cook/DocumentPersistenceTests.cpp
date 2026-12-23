// What the document file carries besides components: authored names, per-entity
// view flags, and parentage. Each is captured by saving to JSON and loading
// into a fresh document, because that is the trip a designer's work actually
// takes; matching across the trip goes through persistent ids, since entity
// handles do not survive it.

#include "document/DocumentCook.h"
#include "document/DocumentCookSnapshot.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/EntityNameComponent.h"
#include "document/LinkCook.h"
#include "document/BrushComponents.h"
#include "document/commands/RenameEntityCommand.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/identity/PersistentIdComponent.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace
{
    class DocumentPersistenceTest : public ::testing::Test
    {
    protected:
        static void SetUpTestSuite() { RegisterDocumentSerializers(); }

        [[nodiscard]] static PersistentEntityId IdOf(const EditorDocument& doc,
                                                     EntityId entity)
        {
            const auto* id =
                doc.GetRegistry().Components.TryGet<PersistentIdComponent>(entity);
            return id != nullptr ? id->Id : PersistentEntityId{};
        }

        [[nodiscard]] static EntityId FindById(const EditorDocument& doc,
                                               PersistentEntityId id)
        {
            for (EntityId entity : doc.GetScene().GetAllEntities())
                if (IdOf(doc, entity) == id)
                    return entity;
            return {};
        }

        [[nodiscard]] static std::string NameOf(const EditorDocument& doc,
                                                EntityId entity)
        {
            const auto* name =
                doc.GetRegistry().Components.TryGet<EntityNameComponent>(entity);
            return name != nullptr ? std::string(name->Value.View()) : std::string();
        }

        LoggingProvider Logging;
    };

    TEST_F(DocumentPersistenceTest, NameRoundTripsThroughTheDocumentFile)
    {
        EditorDocument source(Logging);
        const EntityId entity = source.GetScene().CreateEntity(Vec3d{});
        auto rename = MakeRenameEntityCommand(entity, "North Door",
                                              source.GetScene(), source);
        ASSERT_NE(rename, nullptr);
        rename->Execute();
        const PersistentEntityId id = IdOf(source, entity);

        EditorDocument loaded(Logging);
        ASSERT_TRUE(loaded.LoadFromSceneText(source.ToSceneText()));
        const EntityId restored = FindById(loaded, id);
        ASSERT_TRUE(restored.IsValid());
        EXPECT_EQ(NameOf(loaded, restored), "North Door");
    }

    TEST_F(DocumentPersistenceTest, RenameUndoesExactlyAndClearingRemovesTheComponent)
    {
        EditorDocument doc(Logging);
        EditorScene& scene = doc.GetScene();
        const EntityId entity = scene.CreateEntity(Vec3d{});

        auto first = MakeRenameEntityCommand(entity, "Lantern", scene, doc);
        ASSERT_NE(first, nullptr);
        first->Execute();
        EXPECT_EQ(NameOf(doc, entity), "Lantern");

        auto second = MakeRenameEntityCommand(entity, "Brazier", scene, doc);
        ASSERT_NE(second, nullptr);
        second->Execute();
        EXPECT_EQ(NameOf(doc, entity), "Brazier");
        second->Undo();
        EXPECT_EQ(NameOf(doc, entity), "Lantern");

        // Whitespace-only clears: the component exists only while a real name does.
        auto clear = MakeRenameEntityCommand(entity, "   ", scene, doc);
        ASSERT_NE(clear, nullptr);
        clear->Execute();
        EXPECT_EQ(doc.GetRegistry().Components.TryGet<EntityNameComponent>(entity),
                  nullptr);
        clear->Undo();
        EXPECT_EQ(NameOf(doc, entity), "Lantern");

        // Renaming to the current name is a no-op, not an undo entry.
        EXPECT_EQ(MakeRenameEntityCommand(entity, "Lantern", scene, doc), nullptr);
    }

    TEST_F(DocumentPersistenceTest, ViewFlagsRoundTripThroughTheDocumentFile)
    {
        EditorDocument source(Logging);
        EditorScene& scene = source.GetScene();
        const EntityId hidden = scene.CreateEntity(Vec3d{});
        const EntityId locked = scene.CreateEntity(Vec3d{});
        const EntityId plain = scene.CreateEntity(Vec3d{});
        scene.SetEntityVisible(hidden, false);
        scene.SetEntityLocked(locked, true);
        const PersistentEntityId hiddenId = IdOf(source, hidden);
        const PersistentEntityId lockedId = IdOf(source, locked);
        const PersistentEntityId plainId = IdOf(source, plain);

        EditorDocument loaded(Logging);
        ASSERT_TRUE(loaded.LoadFromSceneText(source.ToSceneText()));
        const EditorScene& loadedScene = loaded.GetScene();
        EXPECT_FALSE(loadedScene.IsEntityVisible(FindById(loaded, hiddenId)));
        EXPECT_FALSE(loadedScene.IsEntityLocked(FindById(loaded, hiddenId)));
        EXPECT_TRUE(loadedScene.IsEntityVisible(FindById(loaded, lockedId)));
        EXPECT_TRUE(loadedScene.IsEntityLocked(FindById(loaded, lockedId)));
        EXPECT_TRUE(loadedScene.IsEntityVisible(FindById(loaded, plainId)));
        EXPECT_FALSE(loadedScene.IsEntityLocked(FindById(loaded, plainId)));
    }

    TEST_F(DocumentPersistenceTest, HierarchyRoundTripsThroughTheDocumentFile)
    {
        EditorDocument source(Logging);
        EditorScene& scene = source.GetScene();
        const EntityId root = scene.CreateEntity(Vec3d{ 1.0f, 0.0f, 0.0f });
        const EntityId middle = scene.CreateEntity(Vec3d{ 0.0f, 2.0f, 0.0f });
        const EntityId leaf = scene.CreateEntity(Vec3d{ 0.0f, 0.0f, 3.0f });
        ASSERT_TRUE(scene.SetParent(middle, root));
        ASSERT_TRUE(scene.SetParent(leaf, middle));
        const PersistentEntityId rootId = IdOf(source, root);
        const PersistentEntityId middleId = IdOf(source, middle);
        const PersistentEntityId leafId = IdOf(source, leaf);

        EditorDocument loaded(Logging);
        ASSERT_TRUE(loaded.LoadFromSceneText(source.ToSceneText()));
        EditorScene& loadedScene = loaded.GetScene();

        const EntityId loadedRoot = FindById(loaded, rootId);
        const EntityId loadedMiddle = FindById(loaded, middleId);
        const EntityId loadedLeaf = FindById(loaded, leafId);
        ASSERT_TRUE(loadedRoot.IsValid());
        ASSERT_TRUE(loadedMiddle.IsValid());
        ASSERT_TRUE(loadedLeaf.IsValid());
        EXPECT_EQ(loadedScene.GetParent(loadedRoot), EntityId{});
        EXPECT_EQ(loadedScene.GetParent(loadedMiddle), loadedRoot);
        EXPECT_EQ(loadedScene.GetParent(loadedLeaf), loadedMiddle);

        // Locals are the authored values, so the composed world position
        // reproduces after the trip.
        loadedScene.RefreshDerivedTransforms();
        const Transform3f* world = loadedScene.TryGetWorldTransform(loadedLeaf);
        ASSERT_NE(world, nullptr);
        EXPECT_NEAR(world->Position.X, 1.0f, 1.0e-4f);
        EXPECT_NEAR(world->Position.Y, 2.0f, 1.0e-4f);
        EXPECT_NEAR(world->Position.Z, 3.0f, 1.0e-4f);
    }

    TEST_F(DocumentPersistenceTest, PassthroughSceneStripsEditorAnnotations)
    {
        namespace fs = std::filesystem;
        const fs::path root = fs::temp_directory_path() / "sencha_persist_strip";
        fs::create_directories(root);

        EditorDocument doc(Logging);
        const EntityId entity = doc.GetScene().CreateEntity(Vec3d{});
        auto rename = MakeRenameEntityCommand(entity, "Editor Only Name",
                                              doc.GetScene(), doc);
        ASSERT_NE(rename, nullptr);
        rename->Execute();

        const std::optional<DocumentCookInput> input =
            CollectLevelCookInput(doc, root, 16.0, Logging);
        ASSERT_TRUE(input.has_value());

        const JsonValue& scene = input->Snapshot().PassthroughScene;
        ASSERT_TRUE(scene.IsObject());
        const JsonValue* entities = scene.Find("entities");
        ASSERT_NE(entities, nullptr);
        for (const JsonValue& entityJson : entities->AsArray())
        {
            const JsonValue* components = entityJson.Find("components");
            if (components == nullptr || !components->IsObject())
                continue;
            for (const auto& [key, value] : components->AsObject())
            {
                EXPECT_NE(key, "name") << "authored names must not reach the cook";
                EXPECT_FALSE(IsEditorOnlyComponent(key)) << key;
            }
        }

        std::error_code ec;
        fs::remove_all(root, ec);
    }

    // The cook strips by declaration, so the declaration is the contract: the
    // authoring-only components are declared, and runtime components are not --
    // including Nav Link, which reaches the runtime through the navigation file.
    TEST_F(DocumentPersistenceTest, EditorOnlyComponentsAreDeclaredAtRegistration)
    {
        for (std::string_view key : { "name", "brush", "baked_brush", "volume", "decal" })
            EXPECT_TRUE(IsEditorOnlyComponent(key)) << key;
        for (std::string_view key : { "Transform", "Nav Link", "ArrivalPoint", "unknown" })
            EXPECT_FALSE(IsEditorOnlyComponent(key)) << key;
    }

    // A scene saved while Kyusu still had the spatial model (spaces, their
    // generated walls and openings) loads without those components: the walls
    // stay where they stood as plain brushes, the space as a plain volume.
    TEST_F(DocumentPersistenceTest, AnOldSpatialModelSceneLoadsAsPlainBrushes)
    {
        namespace fs = std::filesystem;
        const fs::path fixture = fs::path(SENCHA_REPO_ROOT) / "test/fixtures/retired_spatial_model/hall.sscene";
        std::ifstream in(fixture, std::ios::binary);
        ASSERT_TRUE(in) << fixture;
        const std::string source{ std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
        for (std::string_view key : { " space:", " shell:", " opening:", " generated_wall:" })
            ASSERT_NE(source.find(key), std::string::npos) << "the fixture carries " << key;

        EditorDocument doc(Logging);
        ASSERT_TRUE(doc.Load(fixture.string()));
        EXPECT_FALSE(doc.IsDirty()) << "dropping them is no edit to save";
        const EditorScene& scene = doc.GetScene();
        const World& world = doc.GetRegistry().Components;
        const auto named = [&](std::string_view name) {
            for (const EntityId entity : scene.GetAllEntities())
                if (NameOf(doc, entity) == name)
                    return entity;
            return EntityId{};
        };
        const EntityId hall = named("Hall");
        const EntityId wall = named("Hall wall");
        const EntityId door = named("Door");
        ASSERT_TRUE(hall.IsValid());
        ASSERT_TRUE(wall.IsValid());
        ASSERT_TRUE(door.IsValid());
        EXPECT_NE(scene.TryGetBrushMesh(hall), nullptr);
        EXPECT_TRUE(world.HasComponent<BrushVolume>(hall)) << "the space stays a volume";
        EXPECT_NE(scene.TryGetBrushMesh(wall), nullptr) << "the wall stays a brush";
        EXPECT_FALSE(world.HasComponent<BrushVolume>(wall));
        EXPECT_EQ(scene.GetParent(wall), hall) << "the wall stays where the space held it";
        EXPECT_EQ(scene.GetParent(door), hall);
        EXPECT_EQ(scene.GetEntityCount(), 3u);

        const std::string saved = doc.ToSceneText();
        for (std::string_view key : { " space:", " shell:", " opening:", " generated_wall:" })
            EXPECT_EQ(saved.find(key), std::string::npos) << "the next save leaves out " << key;
        EXPECT_NE(saved.find(" volume:"), std::string::npos);

        std::ifstream again(fixture, std::ios::binary);
        const std::string after{ std::istreambuf_iterator<char>(again), std::istreambuf_iterator<char>() };
        EXPECT_EQ(after, source) << "loading never rewrites the authored file";
    }
} // namespace

namespace
{
    // The retention contract on the live document: comments and unknowns ride
    // through a load-edit-save cycle, while values a serializer owns are always
    // the live state's -- a stale copy in the file must never win.
    TEST_F(DocumentPersistenceTest, SavePreservesCommentsAndUnknownsButNotStaleValues)
    {
        constexpr std::string_view source = R"({
  format_version: 3,
  entities: [
    // the boss door
    { id: '00000000000000aa',
      components: {
        // where it stands
        Transform: { local: { position: [1, 2, 3], rotation: [0, 0, 0, 1],
                              scale: [1, 1, 1] },
                     future_field: { flag: true } },
        FutureGameComponent: { charge: 7 },
      } },
  ],
  future_root_feature: { enabled: true },
})";
        EditorDocument doc(Logging);
        ASSERT_TRUE(doc.LoadFromSceneText(source));
        const EntityId entity = doc.GetScene().GetAllEntities()[0];

        // A live edit after the load: the file's transform value is now stale.
        Transform3f moved = *doc.GetScene().TryGetLocalTransform(entity);
        moved.Position = Vec3d{ 9.0f, 9.0f, 9.0f };
        doc.GetScene().SetTransform(entity, moved);

        const std::string saved = doc.ToSceneText();
        EXPECT_NE(saved.find("// the boss door"), std::string::npos);
        EXPECT_NE(saved.find("// where it stands"), std::string::npos);
        EXPECT_NE(saved.find("FutureGameComponent"), std::string::npos);
        EXPECT_NE(saved.find("future_field"), std::string::npos);
        EXPECT_NE(saved.find("future_root_feature"), std::string::npos);
        // The live value won; the stale file value did not resurrect.
        EXPECT_NE(saved.find("position: [9, 9, 9]"), std::string::npos) << saved;
        EXPECT_EQ(saved.find("position: [1, 2, 3]"), std::string::npos) << saved;

        // And the survivors still parse: a second document sees the unknowns.
        EditorDocument reloaded(Logging);
        ASSERT_TRUE(reloaded.LoadFromSceneText(saved));
        const std::string again = reloaded.ToSceneText();
        EXPECT_EQ(saved, again) << "save-twice must stay byte-identical";
    }
} // namespace

// A level names its materials by id: saved with the id the catalog knows, and
// loaded at wherever that material now is, though the file still says where
// it was.
TEST(DocumentAssetReferences, AMovedMaterialIsFoundByItsId)
{
    RegisterDocumentSerializers();
    LoggingProvider logging;
    ComponentSerializerRegistry serializers;
    RuntimeAssets assets(logging, serializers, RuntimeAssets::ReferenceOnly{});
    const auto record = [](std::string path) {
        AssetRecord material;
        material.Type = AssetType::Material;
        material.SourceKind = AssetSourceKind::File;
        material.Path = std::move(path);
        return material;
    };
    ASSERT_TRUE(assets.Registry.Register(record("asset://materials/old.smat")));
    const AssetId id = assets.Registry.FindByPath("asset://materials/old.smat")->Id;

    EditorDocument source(logging);
    source.SetAssetEnvironment(assets);
    source.SetDefaultMaterial(AssetRef{ AssetType::Material, "asset://materials/old.smat" });
    const EntityId brush = source.GetScene().CreateBrush(Vec3d{});
    const BrushId mesh = source.GetScene().TryGetBrush(brush)->Id;
    BrushMesh faces = *source.GetScene().GetBrushMeshStore().Find(mesh);
    faces.Faces[0].Material.Material = AssetRef{ AssetType::Material, "asset://materials/old.smat" };
    source.GetScene().GetBrushMeshStore().Set(mesh, faces);
    const std::string text = source.ToSceneText();
    EXPECT_NE(text.find(AssetIdToString(id)), std::string::npos) << "saved by its id";

    ASSERT_TRUE(assets.Registry.Unregister("asset://materials/old.smat"));
    ASSERT_TRUE(assets.Registry.Register(record("asset://materials/new.smat")));
    ASSERT_TRUE(assets.Registry.AssignId("asset://materials/new.smat", id));

    EditorDocument loaded(logging);
    loaded.SetAssetEnvironment(assets);
    ASSERT_TRUE(loaded.LoadFromSceneText(text));
    EXPECT_EQ(loaded.GetDefaultMaterial().Path, "asset://materials/new.smat");
    bool found = false;
    for (const auto& [brushId, brushRecord] : loaded.GetScene().GetBrushMeshStore().All())
        found = found || brushRecord.Mesh.Faces[0].Material.Material.Path == "asset://materials/new.smat";
    EXPECT_TRUE(found) << "the face follows its material";
}
