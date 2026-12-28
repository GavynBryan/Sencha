#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/commands/DeleteEntityCommand.h"
#include "selection/SelectionContext.h"
#include "selection/SelectionService.h"

#include <core/logging/LoggingProvider.h>
#include <render/PointLightComponent.h>
#include <render/SpotLightComponent.h>
#include <world/transform/TransformComponents.h>
#include <world/identity/PersistentIdComponent.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace
{
namespace fs = std::filesystem;

class PrefabExtendsProjectionTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        Root = fs::temp_directory_path()
            / ("sencha_prefab_extends_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        fs::remove_all(Root);
        fs::create_directories(Root / "props");

        EditorDocument base(Logging);
        const EntityId post = base.GetScene().CreateEntity(Vec3d{ 0, 0, 0 });
        const EntityId light = base.GetScene().CreateEntity(Vec3d{ 0, 2, 0 });
        PointLightComponent lamp{};
        lamp.Intensity = 5.0f;
        lamp.Range = 3.0f;
        base.GetScene().GetRegistry().Components.AddComponent(light, lamp);
        ASSERT_TRUE(base.GetScene().SetParent(light, post));
        ASSERT_TRUE(base.SaveAs((Root / "props/lamp_post.sscene").generic_string()));
        PostId = IdOf(base, post);
        LightId = IdOf(base, light);
    }

    void TearDown() override
    {
        std::error_code ec;
        fs::remove_all(Root, ec);
    }

    [[nodiscard]] static PersistentEntityId IdOf(const EditorDocument& doc, EntityId entity)
    {
        const auto* id = doc.GetRegistry().Components.TryGet<PersistentIdComponent>(entity);
        return id != nullptr ? id->Id : PersistentEntityId{};
    }

    [[nodiscard]] static EntityId FindById(const EditorDocument& doc, PersistentEntityId id)
    {
        for (EntityId entity : doc.GetScene().GetAllEntities())
            if (IdOf(doc, entity) == id)
                return entity;
        return {};
    }

    [[nodiscard]] EditorDocument Load(std::string_view text)
    {
        EditorDocument doc(Logging);
        doc.SetContentRoots({ Root });
        EXPECT_TRUE(doc.LoadFromSceneText(text));
        return doc;
    }

    [[nodiscard]] static PointLightComponent* Lamp(EditorDocument& doc, PersistentEntityId id)
    {
        return doc.GetScene().GetRegistry().Components.TryGet<PointLightComponent>(FindById(doc, id));
    }

    static constexpr std::string_view kDerived = "{ format_version: 3, extends: 'asset://props/lamp_post.sscene', entities: [] }";

    LoggingProvider Logging;
    fs::path Root;
    PersistentEntityId PostId;
    PersistentEntityId LightId;
};
} // namespace

TEST_F(PrefabExtendsProjectionTest, TheBasesEntitiesAreLiveUnderTheirOwnIds)
{
    EditorDocument derived = Load(kDerived);
    const EntityId light = FindById(derived, LightId);
    ASSERT_TRUE(light.IsValid());
    EXPECT_TRUE(derived.IsInherited(light));
    EXPECT_FALSE(derived.IsSceneInstanceMember(light)) << "not a placement member: no scene_instance on cook";
    EXPECT_EQ(derived.GetScene().GetParent(light), FindById(derived, PostId));
    ASSERT_NE(Lamp(derived, LightId), nullptr);
    EXPECT_EQ(Lamp(derived, LightId)->Range, 3.0f);
    EXPECT_TRUE(derived.GetProjectionDiagnostics().Clean());
}

TEST_F(PrefabExtendsProjectionTest, AnEditToAnInheritedEntityIsTheDocumentsSparsePatch)
{
    EditorDocument derived = Load(kDerived);
    Lamp(derived, LightId)->Intensity = 40.0f;
    const std::string saved = derived.ToSceneText();
    EXPECT_NE(saved.find("patch"), std::string::npos) << saved;
    EXPECT_NE(saved.find("intensity"), std::string::npos) << saved;
    EXPECT_EQ(saved.find("range"), std::string::npos) << "only what changed\n" << saved;
    EXPECT_EQ(saved.find(PersistentEntityIdToString(LightId) + "', components"), std::string::npos)
        << "an inherited entity is never written as a local\n" << saved;

    EditorDocument reopened = Load(saved);
    ASSERT_NE(Lamp(reopened, LightId), nullptr);
    EXPECT_EQ(Lamp(reopened, LightId)->Intensity, 40.0f);
    EXPECT_EQ(Lamp(reopened, LightId)->Range, 3.0f);
    EXPECT_EQ(reopened.ToSceneText(), saved) << "an editless save changes nothing";
}

TEST_F(PrefabExtendsProjectionTest, ABaseChangeReachesWhatTheChildDidNotTouch)
{
    EditorDocument derived = Load(kDerived);
    Lamp(derived, LightId)->Intensity = 40.0f;
    EditorDocument child = Load(derived.ToSceneText());

    {
        const fs::path basePath = Root / "props/lamp_post.sscene";
        std::ifstream in(basePath);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const std::size_t at = text.find("range: 3");
        ASSERT_NE(at, std::string::npos) << text;
        text.replace(at, 8, "range: 9");
        std::ofstream(basePath, std::ios::trunc) << text;
    }
    const std::string saved[] = { std::string("asset://props/lamp_post.sscene") };
    ASSERT_TRUE(child.ReloadDependentSources(saved));
    ASSERT_NE(Lamp(child, LightId), nullptr);
    EXPECT_EQ(Lamp(child, LightId)->Range, 9.0f) << "the base's new value";
    EXPECT_EQ(Lamp(child, LightId)->Intensity, 40.0f) << "the child's own override";
}

TEST_F(PrefabExtendsProjectionTest, RemovingAnInheritedComponentIsWrittenAsARemoval)
{
    EditorDocument derived = Load(kDerived);
    derived.GetScene().GetRegistry().Components.RemoveComponent<PointLightComponent>(FindById(derived, LightId));
    const std::string saved = derived.ToSceneText();
    EXPECT_NE(saved.find("PointLight: null"), std::string::npos) << saved;

    EditorDocument reopened = Load(saved);
    EXPECT_TRUE(FindById(reopened, LightId).IsValid()) << "the entity stays; its component goes";
    EXPECT_EQ(Lamp(reopened, LightId), nullptr);
}

TEST_F(PrefabExtendsProjectionTest, ALocalBeneathAnInheritedEntityStaysALocal)
{
    EditorDocument derived = Load(kDerived);
    const EntityId added = derived.GetScene().CreateEntity(Vec3d{ 1, 0, 0 });
    ASSERT_TRUE(derived.GetScene().SetParent(added, FindById(derived, PostId)));
    const PersistentEntityId addedId = IdOf(derived, added);
    const std::string saved = derived.ToSceneText();
    EXPECT_EQ(saved.find("add_entities"), std::string::npos) << saved;

    EditorDocument reopened = Load(saved);
    const EntityId again = FindById(reopened, addedId);
    ASSERT_TRUE(again.IsValid());
    EXPECT_FALSE(reopened.IsInherited(again));
    EXPECT_EQ(reopened.GetScene().GetParent(again), FindById(reopened, PostId));
}

TEST_F(PrefabExtendsProjectionTest, DeletingAnInheritedEntityDeletesOnlyWhatThisDocumentAuthoredBeneathIt)
{
    EditorDocument derived = Load(kDerived);
    const EntityId post = FindById(derived, PostId);
    const EntityId added = derived.GetScene().CreateEntity(Vec3d{ 1, 0, 0 });
    ASSERT_TRUE(derived.GetScene().SetParent(added, post));
    const PersistentEntityId addedId = IdOf(derived, added);

    SelectionContext context;
    SelectionService selection(context);
    selection.BindDocument(&derived.GetScene().GetRegistry().Components);
    const EntityId doomed[] = { post };
    std::unique_ptr<ICommand> command = MakeDeleteEntitiesCommand(doomed, derived.GetScene(), derived, selection);
    ASSERT_NE(command, nullptr);
    command->Execute();
    EXPECT_TRUE(FindById(derived, PostId).IsValid()) << "the base's entity is the base's to remove";
    EXPECT_TRUE(FindById(derived, LightId).IsValid());
    EXPECT_FALSE(FindById(derived, addedId).IsValid()) << "what this document added beneath it goes";
}

TEST_F(PrefabExtendsProjectionTest, ALevelAtARetiredFormatIsNotOpenedButNamesTheCommand)
{
    EditorDocument level(Logging);
    std::string error;
    EXPECT_FALSE(level.LoadFromSceneText("{ format_version: 1, entities: [] }", &error));
    EXPECT_NE(error.find("kyusu_batch --upgrade-scenes"), std::string::npos) << error;
}

TEST_F(PrefabExtendsProjectionTest, AChildIsRebuiltWhenItsMissingBaseAppears)
{
    EditorDocument derived(Logging);
    derived.SetContentRoots({ Root });
    (void)derived.LoadFromSceneText("{ format_version: 3, extends: 'asset://props/later.sscene', entities: [] }");
    EXPECT_FALSE(FindById(derived, PostId).IsValid());
    EXPECT_FALSE(derived.SourcesChangedOnDisk());

    fs::copy_file(Root / "props/lamp_post.sscene", Root / "props/later.sscene");
    EXPECT_TRUE(derived.SourcesChangedOnDisk());
    EXPECT_TRUE(derived.DependsOnSource("asset://props/later.sscene"));
    const std::vector<std::string> appeared{ "asset://props/later.sscene" };
    EXPECT_TRUE(derived.ReloadDependentSources(appeared));
    EXPECT_TRUE(FindById(derived, PostId).IsValid()) << "the base's entities arrive once it does";
}

TEST_F(PrefabExtendsProjectionTest, AnAbstractPrefabIsNeverPlaced)
{
    std::ofstream(Root / "props/glow.sscene")
        << "{ format_version: 3, abstract: true, entities: [ { id: '00000000000000f1', components: {} } ] }";
    EditorDocument level = Load("{ format_version: 3, entities: [] }");
    std::string error;
    EXPECT_FALSE(level.PlaceSceneInstance("asset://props/glow.sscene", Transform3f::Identity(), {}, &error).IsValid());
    EXPECT_NE(error.find("abstract"), std::string::npos) << error;
}

TEST_F(PrefabExtendsProjectionTest, WhatIsAddedBeneathAnInheritedEntityStaysPutWhenTheBaseIsReadAgain)
{
    EditorDocument derived = Load(kDerived);
    EditorScene& scene = derived.GetScene();
    const EntityId added = scene.CreateEntity(Vec3d{ 1, 0, 0 });
    ASSERT_TRUE(scene.SetParent(added, FindById(derived, LightId)));
    const std::vector<std::string> base{ "asset://props/lamp_post.sscene" };
    const auto standsUnderTheLamp = [&](EditorDocument& document, EntityId entity) {
        EXPECT_EQ(document.GetScene().GetParent(entity), FindById(document, LightId));
        EXPECT_EQ(document.GetScene().TryGetLocalTransform(entity)->Position, Vec3d(1, 0, 0));
    };
    ASSERT_TRUE(derived.ReloadDependentSources(base));
    standsUnderTheLamp(derived, added);

    EditorDocument reopened = Load(derived.ToSceneText());
    ASSERT_TRUE(reopened.ReloadDependentSources(base));
    standsUnderTheLamp(reopened, FindById(reopened, IdOf(derived, added)));
}

TEST_F(PrefabExtendsProjectionTest, ExtendingNothingAndThenTheSameAgainLosesNothing)
{
    EditorDocument derived = Load(kDerived);
    Lamp(derived, LightId)->Intensity = 40.0f;
    const EntityId added = derived.GetScene().CreateEntity(Vec3d{ 1, 0, 0 });
    ASSERT_TRUE(derived.GetScene().SetParent(added, FindById(derived, LightId)));
    const std::string before = derived.ToSceneText();
    const SceneEnvelope envelope = derived.GetEnvelope();

    derived.SetEnvelope({});
    EXPECT_FALSE(FindById(derived, LightId).IsValid());
    EXPECT_FALSE(derived.GetScene().GetParent(added).IsValid());
    EXPECT_TRUE(derived.IsDirty());

    derived.SetEnvelope(envelope);
    EXPECT_EQ(derived.ToSceneText(), before);
}

TEST_F(PrefabExtendsProjectionTest, WhatWasMovedWhileItsParentWasGoneIsLeftWhereItWasPut)
{
    EditorDocument derived = Load(kDerived);
    const EntityId added = derived.GetScene().CreateEntity(Vec3d{ 1, 0, 0 });
    ASSERT_TRUE(derived.GetScene().SetParent(added, FindById(derived, LightId)));
    const SceneEnvelope envelope = derived.GetEnvelope();
    derived.SetEnvelope({});
    derived.GetScene().GetRegistry().Components.TryGet<LocalTransform>(added)->Value.Position = Vec3d(9, 0, 0);
    derived.SetEnvelope(envelope);
    EXPECT_FALSE(derived.GetScene().GetParent(added).IsValid());
    EXPECT_EQ(derived.GetScene().TryGetLocalTransform(added)->Position, Vec3d(9, 0, 0));
}

TEST_F(PrefabExtendsProjectionTest, MakingAPrefabAbstractKeepsItsEntities)
{
    EditorDocument derived = Load(kDerived);
    const EntityId light = FindById(derived, LightId);
    SceneEnvelope envelope = derived.GetEnvelope();
    envelope.Abstract = true;
    derived.SetEnvelope(envelope);
    EXPECT_TRUE(derived.IsAbstract());
    EXPECT_EQ(FindById(derived, LightId), light) << "nothing it is built from changed";
}

TEST_F(PrefabExtendsProjectionTest, EachInheritedValueSaysWhereItCameFromWhateverIsChangedHere)
{
    std::ofstream(Root / "props/dim.sscene")
        << "{ format_version: 3, abstract: true, entities: [ { id: '00000000000000f1', components: { PointLight: { range: 1 } } } ] }";
    EditorDocument derived = Load("{ format_version: 3, extends: 'asset://props/lamp_post.sscene', includes: [ { fragment: "
                                  "'asset://props/dim.sscene', onto: '"
                                  + PersistentEntityIdToString(LightId) + "' } ], patch: { '"
                                  + PersistentEntityIdToString(LightId)
                                  + "': { PointLight: { intensity: 40 } } }, entities: [] }");
    ASSERT_EQ(Lamp(derived, LightId)->Intensity, 40.0f);
    ASSERT_EQ(Lamp(derived, LightId)->Range, 1.0f);
    const CompositionProvenance* provenance = derived.InheritedProvenanceOf(FindById(derived, LightId));
    ASSERT_NE(provenance, nullptr);
    const auto from = [&](std::string_view path) {
        const CompositionOrigin* origin = FindCompositionOrigin(*provenance, path);
        return origin != nullptr ? origin->Asset : std::string{};
    };
    EXPECT_EQ(from("$.PointLight.range"), "asset://props/dim.sscene");
    EXPECT_EQ(from("$.PointLight.intensity"), "asset://props/lamp_post.sscene") << "what it is without the change made here";
}

TEST_F(PrefabExtendsProjectionTest, ASceneIsNotBuiltFromWhatIsBuiltFromIt)
{
    const fs::path child = Root / "props/child.sscene";
    std::ofstream(child) << kDerived;
    EditorDocument base(Logging);
    base.SetContentRoots({ Root });
    ASSERT_TRUE(base.Load((Root / "props/lamp_post.sscene").generic_string()));
    std::string error;
    EXPECT_FALSE(base.CanBuildFrom({ .Extends = "asset://props/child.sscene" }, error));
    EXPECT_NE(error.find("child"), std::string::npos) << error;
    EXPECT_FALSE(base.CanBuildFrom({ .Extends = "asset://props/lamp_post.sscene" }, error)) << "nor from itself";
    EXPECT_FALSE(base.CanBuildFrom({ .Extends = "asset://props/nowhere.sscene" }, error));

    EditorDocument other = Load("{ format_version: 3, entities: [] }");
    EXPECT_TRUE(other.CanBuildFrom({ .Extends = "asset://props/child.sscene" }, error)) << error;
}

TEST_F(PrefabExtendsProjectionTest, TheBaseIsSavedByItsId)
{
    EditorDocument named(Logging);
    named.SetContentRoots({ Root });
    ASSERT_TRUE(named.LoadFromSceneText(kDerived));
    const std::string saved = named.ToSceneText();
    const AssetId id = named.GetEnvelope().ExtendsId;
    ASSERT_TRUE(id.IsValid());
    EXPECT_NE(saved.find(AssetIdToString(id)), std::string::npos) << saved;
    EXPECT_EQ(saved, Load(saved).ToSceneText());
}

TEST_F(PrefabExtendsProjectionTest, AnAddARemovalAndAnEditOnAnInheritedEntityAreOnePatch)
{
    EditorDocument derived = Load(kDerived);
    World& world = derived.GetScene().GetRegistry().Components;
    const EntityId light = FindById(derived, LightId);
    world.RemoveComponent<PointLightComponent>(light);
    world.AddComponent(light, SpotLightComponent{});
    world.TryGet<LocalTransform>(light)->Value.Position.X = 4.0f;
    const std::string saved = derived.ToSceneText();
    EXPECT_EQ(saved.find("remove:"), std::string::npos) << saved;
    EXPECT_EQ(saved.find("add:"), std::string::npos) << saved;
    EXPECT_NE(saved.find("PointLight: null"), std::string::npos) << saved;
    EXPECT_NE(saved.find("SpotLight: {"), std::string::npos) << saved;

    EditorDocument reopened = Load(saved);
    const EntityId again = FindById(reopened, LightId);
    EXPECT_EQ(Lamp(reopened, LightId), nullptr);
    EXPECT_NE(reopened.GetScene().GetRegistry().Components.TryGet<SpotLightComponent>(again), nullptr);
    EXPECT_EQ(reopened.GetScene().GetRegistry().Components.TryGet<LocalTransform>(again)->Value.Position.X, 4.0f);
    EXPECT_EQ(reopened.ToSceneText(), saved);
}

TEST_F(PrefabExtendsProjectionTest, WhatIsMovedBeneathAnInheritedEntityDoesNotGoBackToTheParentInTheFile)
{
    EditorDocument first = Load(kDerived);
    const EntityId crate = first.GetScene().CreateEntity(Vec3d{ 5, 0, 0 });
    const EntityId lid = first.GetScene().CreateEntity(Vec3d{ 0, 1, 0 });
    ASSERT_TRUE(first.GetScene().SetParent(lid, crate));
    const PersistentEntityId lidId = IdOf(first, lid);

    EditorDocument derived = Load(first.ToSceneText());
    ASSERT_TRUE(derived.GetScene().SetParent(FindById(derived, lidId), FindById(derived, LightId)));
    const std::vector<std::string> base{ "asset://props/lamp_post.sscene" };
    ASSERT_TRUE(derived.ReloadDependentSources(base));
    EXPECT_EQ(derived.GetScene().GetParent(FindById(derived, lidId)), FindById(derived, LightId));
}

TEST_F(PrefabExtendsProjectionTest, APrefabPlacedBeneathAnInheritedEntityWaitsForItToComeBack)
{
    std::ofstream(Root / "props/crate.sscene")
        << "{ format_version: 3, entities: [ { id: '00000000000000c1', components: {} } ] }";
    EditorDocument derived = Load(kDerived);
    Transform3f place = Transform3f::Identity();
    place.Position = Vec3d(0, 0, 2);
    const SceneInstanceId crate = derived.PlaceSceneInstance("asset://props/crate.sscene", place, LightId);
    ASSERT_TRUE(crate.IsValid());
    const PersistentEntityId root{ crate.Value };
    ASSERT_EQ(derived.GetScene().GetParent(FindById(derived, root)), FindById(derived, LightId));

    const SceneEnvelope envelope = derived.GetEnvelope();
    derived.SetEnvelope({});
    ASSERT_FALSE(derived.GetScene().GetParent(FindById(derived, root)).IsValid());
    derived.SetEnvelope(envelope);
    EXPECT_EQ(derived.GetScene().GetParent(FindById(derived, root)), FindById(derived, LightId));
    EXPECT_EQ(derived.GetScene().TryGetLocalTransform(FindById(derived, root))->Position, Vec3d(0, 0, 2));
}

TEST_F(PrefabExtendsProjectionTest, WhatIsGivenAnotherParentWhileItWaitsStaysThere)
{
    EditorDocument derived = Load(kDerived);
    const EntityId sign = derived.GetScene().CreateEntity(Vec3d{ 1, 0, 0 });
    ASSERT_TRUE(derived.GetScene().SetParent(sign, FindById(derived, LightId)));
    std::ofstream(Root / "props/lamp_post.sscene", std::ios::trunc)
        << "{ format_version: 3, entities: [ { id: '" << PersistentEntityIdToString(PostId) << "', components: {} } ] }";
    const std::vector<std::string> base{ "asset://props/lamp_post.sscene" };
    ASSERT_TRUE(derived.ReloadDependentSources(base));
    ASSERT_FALSE(derived.GetScene().GetParent(sign).IsValid());

    ASSERT_TRUE(derived.GetScene().SetParent(sign, FindById(derived, PostId)));
    *derived.GetScene().GetRegistry().Components.TryGet<LocalTransform>(sign) = { Transform3f::Translation(Vec3d(0, 3, 0)) };
    ASSERT_TRUE(derived.ReloadDependentSources(base));
    EXPECT_EQ(derived.GetScene().GetParent(sign), FindById(derived, PostId));
    EXPECT_EQ(derived.GetScene().TryGetLocalTransform(sign)->Position, Vec3d(0, 3, 0));
}

TEST_F(PrefabExtendsProjectionTest, SavingWhileTheParentIsGoneKeepsWhatHangsFromIt)
{
    std::ofstream(Root / "props/crate.sscene")
        << "{ format_version: 3, entities: [ { id: '00000000000000c1', components: {} } ] }";
    EditorDocument derived = Load(kDerived);
    const EntityId sign = derived.GetScene().CreateEntity(Vec3d{ 1, 0, 0 });
    ASSERT_TRUE(derived.GetScene().SetParent(sign, FindById(derived, LightId)));
    const PersistentEntityId crate{
        derived.PlaceSceneInstance("asset://props/crate.sscene", Transform3f::Identity(), LightId).Value };

    const fs::path file = Root / "props/lamp_post.sscene";
    std::ifstream whole(file);
    const std::string text{ std::istreambuf_iterator<char>(whole), {} };
    std::ofstream(file, std::ios::trunc) << "{ format_version: 3, entities: [ { id: '" << PersistentEntityIdToString(PostId)
                                         << "', components: {} } ] }";
    const std::vector<std::string> base{ "asset://props/lamp_post.sscene" };
    ASSERT_TRUE(derived.ReloadDependentSources(base));
    ASSERT_FALSE(derived.GetScene().GetParent(sign).IsValid());
    EXPECT_EQ(derived.GetProjectionDiagnostics().Composition.size(), 2u) << "one for each that lost its parent";
    const std::string saved = derived.ToSceneText();

    std::ofstream(file, std::ios::trunc) << text;
    EditorDocument reopened = Load(saved);
    const EntityId light = FindById(reopened, LightId);
    ASSERT_TRUE(light.IsValid());
    const EntityId again = FindById(reopened, IdOf(derived, sign));
    EXPECT_EQ(reopened.GetScene().GetParent(again), light);
    EXPECT_EQ(reopened.GetScene().TryGetLocalTransform(again)->Position, Vec3d(1, 0, 0));
    EXPECT_EQ(reopened.GetScene().GetParent(FindById(reopened, crate)), light);
}
