// A prefab made from another: what each value was inherited from and the way back to it, and what the prefab itself
// says it is built from.

#include "../support/LooseContent.h"
#include "WorkspaceFixture.h"

#include "authoring/ComponentPropertySource.h"
#include "document/BrushComponents.h"
#include "document/EntityNameComponent.h"
#include "document/commands/BakeBrushToMeshCommand.h"
#include "properties/PropertyTree.h"
#include "workspace/SceneCompositionProblems.h"
#include "workspace/SceneEnvelopeProperties.h"

#include <assets/data/DataAssetHandle.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/serialization/FourCC.h>
#include <render/PointLightComponent.h>
#include <world/ComponentAssetOwnership.h>
#include <world/serialization/ComponentSerializer.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <tuple>

// Stands for a game's own component that names a definition, as an enemy names its behaviour.
struct MindedProbe
{
    DataAssetHandle Mind;
    float Patience = 1.0f;
};

template <>
struct TypeSchema<MindedProbe>
{
    static constexpr std::string_view Name = "MindedProbe";
    static constexpr std::uint32_t SceneChunkId = MakeFourCC('M', 'N', 'D', 'P');
    static auto Fields()
    {
        return std::tuple{ MakeField("mind", &MindedProbe::Mind).AsDataAsset("test.mind"),
                           MakeField("patience", &MindedProbe::Patience).Default(1.0f) };
    }
};

template <>
struct ComponentTraits<MindedProbe> : SchemaAssetOwnership<MindedProbe>
{
};

namespace
{
constexpr std::string_view kCalm = "asset://data/calm.sdata";
constexpr std::string_view kAngry = "asset://data/angry.sdata";
constexpr std::string_view kGuard = "asset://prefabs/guard.sscene";

// A base, so that the scene lets go of its assets before they go.
class GuardContent
{
protected:
    GuardContent()
    {
        RegisterDocumentSerializers();
        if (EditorSceneSerializers().FindByType(ResolveComponentTypeId<MindedProbe>()) == nullptr)
            (void)EditorSceneSerializers().Register(std::make_unique<ComponentSerializer<MindedProbe>>());
        DataSchema minds;
        minds.TypeName = "test.mind";
        minds.Root.Kind = DataFieldKind::Record;
        EXPECT_TRUE(Assets.DataSchemas.Register(std::move(minds)));
        EXPECT_TRUE(Assets.DataTypes.Register(
            { .Name = "test.mind",
              .Compile = [](const JsonValue&) { return DataAssetCompileResult{ std::make_shared<int>(0), {}, {} }; } }));
        for (const char* mind : { "data/calm.sdata", "data/angry.sdata" })
            Write(mind, R"({ "type": "test.mind", "version": 1, "data": {} })");
        Write("prefabs/guard.sscene", R"({ format_version: 3, entities: [ { id: "00000000000000a1", components: {
            MindedProbe: { mind: "asset://data/calm.sdata", patience: 5 },
            PointLight: { intensity: 5, range: 3 } } } ] })");
        Write("prefabs/lit.sscene", R"({ format_version: 3, abstract: true, entities: [ { id: "00000000000000f1",
            components: { PointLight: { range: 9 } } } ] })");
        (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
    }
    ~GuardContent()
    {
        std::error_code ec;
        std::filesystem::remove_all(Root, ec);
    }

    void Write(const std::string& name, std::string_view text) const
    {
        std::filesystem::create_directories((Root / name).parent_path());
        std::ofstream(Root / name, std::ios::trunc) << text;
    }

    std::filesystem::path Root =
        std::filesystem::temp_directory_path() / ("sencha_prefab_inheritance_" + std::to_string(std::random_device{}()));
    LoggingProvider AssetLogging;
    RuntimeAssets Assets{ AssetLogging, EditorSceneSerializers() };
};

class PrefabInheritanceTest : protected GuardContent, public WorkspaceTest
{
protected:
    void SetUp() override
    {
        Workspace.World.SetContentRoots({ Root });
        Workspace.World.SetAssetEnvironment(Assets);
        Workspace.World.New();
        Open("{ format_version: 3, extends: 'asset://prefabs/guard.sscene', entities: [] }");
    }

    EditorDocument& Document() { return Workspace.World.FocusDocument(); }
    void Open(std::string_view text)
    {
        ASSERT_TRUE(Document().LoadFromSceneText(text));
        SelectTheGuard();
    }
    void SelectTheGuard()
    {
        const std::span<const EntityId> all = Document().GetScene().GetAllEntities();
        ASSERT_EQ(all.size(), 1u);
        Select({ SelectableRef::EntitySelection(Document().GetRegistry().Id, all.front()) });
    }
    template <typename Component>
    const Component* Held()
    {
        const std::span<const EntityId> all = Document().GetScene().GetAllEntities();
        return all.empty() ? nullptr : std::as_const(Document().GetScene().GetRegistry()).Components.TryGet<Component>(all.front());
    }

    [[nodiscard]] static PropertyNode Row(const IPropertySource& source, std::string_view key)
    {
        const std::vector<PropertyNode> nodes = source.Nodes();
        const PropertyNode* row = FindProperty(nodes, key);
        EXPECT_NE(row, nullptr) << key;
        return row != nullptr ? *row : PropertyNode{};
    }
    [[nodiscard]] static std::string Offer(const PropertyNode& row, std::string_view verb)
    {
        const auto found = std::ranges::find(row.Descriptor.Verbs, verb, &PropertyVerb::Id);
        return found != row.Descriptor.Verbs.end() ? found->Label : std::string{};
    }
    PropertyEditResult Commit(IPropertySource& source, std::string_view key, std::string_view value)
    {
        return source.BeginEdit(key) ? source.CommitEdit(key, value) : PropertyEditResult::Gone;
    }

    ComponentPropertySource Rows{ Workspace.World, Workspace.Selection, Commands, Workspace.Affordances->Registry() };
    SceneEnvelopeProperties Card{ Workspace, [this](const std::string& scene) {
                                     Opened = scene;
                                     return true;
                                 } };
    std::string Opened;
};
} // namespace

TEST_F(PrefabInheritanceTest, AnInheritedValueSaysWhereItCameFromUntilItIsSetHere)
{
    PropertyNode intensity = Row(Rows, "PointLight/intensity");
    EXPECT_TRUE(intensity.Descriptor.Tooltip.starts_with("inherited from asset://prefabs/guard.sscene"))
        << intensity.Descriptor.Tooltip;
    EXPECT_FALSE(intensity.Descriptor.Changed);
    EXPECT_EQ(Offer(intensity, "reset"), "");
    EXPECT_EQ(Offer(Row(Rows, "PointLight"), "reset"), "");
    EXPECT_TRUE(Row(Rows, "PointLight").Descriptor.Tooltip.starts_with("inherited from asset://prefabs/guard.sscene"));

    ASSERT_EQ(Commit(Rows, "PointLight/intensity", "40"), PropertyEditResult::Applied);
    intensity = Row(Rows, "PointLight/intensity");
    EXPECT_TRUE(intensity.Descriptor.Tooltip.starts_with("set here"));
    EXPECT_TRUE(intensity.Descriptor.Changed);
    EXPECT_EQ(Offer(intensity, "reset"), "Revert to inherited");
    EXPECT_FALSE(Row(Rows, "PointLight/range").Descriptor.Changed);

    ASSERT_EQ(Rows.Act("PointLight/intensity", "reset", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Held<PointLightComponent>()->Intensity, 5.0f);
    EXPECT_EQ(Document().ToSceneText().find("patch"), std::string::npos) << "nothing is changed here any more";
}

TEST_F(PrefabInheritanceTest, ANamedDefinitionIsPutBackToTheInheritedOne)
{
    ASSERT_EQ(Row(Rows, "MindedProbe/mind").Value, kCalm);
    ASSERT_EQ(Commit(Rows, "MindedProbe/mind", kAngry), PropertyEditResult::Applied);
    const PropertyNode mind = Row(Rows, "MindedProbe/mind");
    EXPECT_TRUE(mind.Descriptor.Changed);
    EXPECT_EQ(Offer(mind, "reset"), "Revert to inherited");

    ASSERT_EQ(Rows.Act("MindedProbe/mind", "reset", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Row(Rows, "MindedProbe/mind").Value, kCalm);
    Commands.Undo();
    EXPECT_EQ(Row(Rows, "MindedProbe/mind").Value, kAngry);
}

TEST_F(PrefabInheritanceTest, AComponentWithADefinitionIsPutBackWholeAsOneStep)
{
    ASSERT_EQ(Commit(Rows, "MindedProbe/mind", kAngry), PropertyEditResult::Applied);
    ASSERT_EQ(Commit(Rows, "MindedProbe/patience", "2"), PropertyEditResult::Applied);
    ASSERT_EQ(Offer(Row(Rows, "MindedProbe"), "reset"), "Revert component to inherited");

    ASSERT_EQ(Rows.Act("MindedProbe", "reset", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Row(Rows, "MindedProbe/mind").Value, kCalm);
    EXPECT_EQ(Held<MindedProbe>()->Patience, 5.0f);
    EXPECT_EQ(Offer(Row(Rows, "MindedProbe"), "reset"), "");

    Commands.Undo();
    EXPECT_EQ(Row(Rows, "MindedProbe/mind").Value, kAngry);
    EXPECT_EQ(Held<MindedProbe>()->Patience, 2.0f);
}

TEST_F(PrefabInheritanceTest, ARemovedComponentStaysInViewAndComesBackAsInherited)
{
    ASSERT_EQ(Rows.Act("MindedProbe", "remove", {}), PropertyEditResult::Applied);
    ASSERT_EQ(Held<MindedProbe>(), nullptr);
    const PropertyNode removed = Row(Rows, "removed/MindedProbe");
    EXPECT_EQ(Offer(removed, "restore"), "Restore");

    ASSERT_EQ(Rows.Act("removed/MindedProbe", "restore", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Row(Rows, "MindedProbe/mind").Value, kCalm);
    EXPECT_EQ(Held<MindedProbe>()->Patience, 5.0f);
    Commands.Undo();
    EXPECT_EQ(Held<MindedProbe>(), nullptr) << "restoring is one step";
    Commands.Redo();
    EXPECT_EQ(Row(Rows, "MindedProbe/mind").Value, kCalm);
}

TEST_F(PrefabInheritanceTest, AComponentAddedHereSaysSo)
{
    const std::string key = "Attributes";
    ASSERT_EQ(Rows.Act("components", "add", key), PropertyEditResult::Applied);
    EXPECT_TRUE(Row(Rows, key).Descriptor.Tooltip.starts_with("Added here"));
    EXPECT_EQ(Offer(Row(Rows, key), "reset"), "") << "there is nothing to go back to";
}

TEST_F(PrefabInheritanceTest, TheCardSaysWhatItExtendsAndOpensIt)
{
    EXPECT_EQ(Row(Card, "extends").Value, kGuard);
    EXPECT_EQ(Row(Card, "abstract").Value, "false");
    ASSERT_EQ(Card.Act("extends", "open", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Opened, kGuard);
    const std::vector<std::string> offered = Card.Candidates("extends");
    EXPECT_NE(std::ranges::find(offered, kGuard), offered.end());
}

TEST_F(PrefabInheritanceTest, ExtendingAnotherIsOneStep)
{
    ASSERT_EQ(Commit(Card, "extends", ""), PropertyEditResult::Applied);
    EXPECT_EQ(Held<PointLightComponent>(), nullptr) << "what it inherited goes";
    Commands.Undo();
    ASSERT_NE(Held<PointLightComponent>(), nullptr);
    EXPECT_EQ(Row(Card, "extends").Value, kGuard);
}

TEST_F(PrefabInheritanceTest, AnIncludedFragmentIsAddedPointedAndDeleted)
{
    ASSERT_EQ(Commit(Card, "includes[0]", "asset://prefabs/lit.sscene"), PropertyEditResult::Applied);
    ASSERT_NE(Held<PointLightComponent>(), nullptr);
    EXPECT_EQ(Held<PointLightComponent>()->Range, 9.0f);
    SelectTheGuard();
    EXPECT_TRUE(Row(Rows, "PointLight/range").Descriptor.Tooltip.starts_with("from asset://prefabs/lit.sscene"));

    const std::vector<EntityReferenceChoice> targets = Card.ReferenceChoices("includes[0].onto");
    ASSERT_EQ(targets.size(), 1u) << "only what it inherits";
    ASSERT_EQ(Commit(Card, "includes[0].onto", targets.front().Value), PropertyEditResult::Applied);
    EXPECT_EQ(Document().GetEnvelope().Includes.front().Onto, PersistentEntityId{ 0xa1 });
    EXPECT_EQ(Commit(Card, "includes[0].onto", "nonsense"), PropertyEditResult::Refused);

    ASSERT_EQ(Card.Act("includes[0]", "delete", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Held<PointLightComponent>()->Range, 3.0f);
}

TEST_F(PrefabInheritanceTest, WhatIsBuiltFromThisPrefabIsRefusedWithTheReason)
{
    ASSERT_TRUE(Document().SaveAs((Root / "prefabs/captain.sscene").generic_string()));
    Write("prefabs/general.sscene", "{ format_version: 3, extends: 'asset://prefabs/captain.sscene', entities: [] }");
    EXPECT_EQ(Commit(Card, "extends", "asset://prefabs/general.sscene"), PropertyEditResult::Refused);
    EXPECT_EQ(Row(Card, "extends").Value, kGuard);
    EXPECT_NE(Row(Card, "refusal").Value.find("general"), std::string::npos);

    ASSERT_EQ(Commit(Card, "abstract", "true"), PropertyEditResult::Applied);
    const std::vector<PropertyNode> after = Card.Nodes();
    EXPECT_EQ(FindProperty(after, "refusal"), nullptr) << "gone with the next change";
    EXPECT_TRUE(Document().IsAbstract());
}

TEST_F(PrefabInheritanceTest, WhatCouldNotBeUsedIsAProblem)
{
    EXPECT_TRUE(SceneCompositionProblems(Document(), {}).empty());
    ASSERT_TRUE(Document().LoadFromSceneText("{ format_version: 3, extends: 'asset://prefabs/guard.sscene', patch: { "
                                             "'00000000000000ff': { PointLight: { range: 1 } } }, entities: [] }"));
    EXPECT_EQ(SceneCompositionProblems(Document(), {}).size(), 1u);
    ASSERT_TRUE(Document().LoadFromSceneText("{ format_version: 3, extends: 'asset://prefabs/gone.sscene', entities: [] }"));
    EXPECT_EQ(SceneCompositionProblems(Document(), {}).size(), 1u);
}

TEST_F(PrefabInheritanceTest, UndoGoesOnPastAChangeToWhatItExtends)
{
    ASSERT_EQ(Rows.Act("PointLight", "remove", {}), PropertyEditResult::Applied);
    ASSERT_EQ(Commit(Rows, "MindedProbe/patience", "2"), PropertyEditResult::Applied);
    ASSERT_EQ(Rows.Act("MindedProbe", "reset", {}), PropertyEditResult::Applied);
    ASSERT_EQ(Commit(Card, "extends", ""), PropertyEditResult::Applied);

    Commands.Undo();
    EXPECT_EQ(Held<MindedProbe>()->Patience, 5.0f);
    Commands.Undo();
    EXPECT_EQ(Held<MindedProbe>()->Patience, 2.0f);
    Commands.Undo();
    EXPECT_EQ(Held<MindedProbe>()->Patience, 5.0f);
    EXPECT_EQ(Held<PointLightComponent>(), nullptr);
    Commands.Undo();
    EXPECT_NE(Held<PointLightComponent>(), nullptr);
    Commands.Redo();
    EXPECT_EQ(Held<PointLightComponent>(), nullptr);
}

TEST_F(PrefabInheritanceTest, NothingOfAnInheritedBrushIsSaidToBeAddedHere)
{
    EditorDocument block(AssetLogging);
    (void)block.GetScene().CreateBrush(Vec3d{}, Vec3d{ 1, 1, 1 });
    ASSERT_TRUE(block.SaveAs((Root / "prefabs/block.sscene").generic_string()));
    Open("{ format_version: 3, extends: 'asset://prefabs/block.sscene', entities: [] }");
    ASSERT_NE(Held<BrushComponent>(), nullptr);
    const std::vector<PropertyNode> rows = Rows.Nodes();
    for (const PropertyNode& row : rows)
        EXPECT_FALSE(row.Descriptor.Tooltip.starts_with("Added here")) << row.Key;
}

TEST_F(PrefabInheritanceTest, WhatDoesNotComposeWithThisSceneIsRefusedAndNothingIsLost)
{
    Open("{ format_version: 3, entities: [ { id: '00000000000000a1', components: { PointLight: { intensity: 7 } } } ] }");
    EXPECT_EQ(Commit(Card, "extends", kGuard), PropertyEditResult::Refused) << "both have an object of that identity";
    EXPECT_NE(FindProperty(Card.Nodes(), "refusal"), nullptr);
    ASSERT_NE(Held<PointLightComponent>(), nullptr);
    EXPECT_EQ(Held<PointLightComponent>()->Intensity, 7.0f);

    Open("{ format_version: 3, extends: 'asset://prefabs/guard.sscene', entities: [] }");
    Write("prefabs/two.sscene", "{ format_version: 3, entities: [ { id: '00000000000000e1', components: {} }, "
                                "{ id: '00000000000000e2', components: {} } ] }");
    EXPECT_EQ(Commit(Card, "includes[0]", "asset://prefabs/two.sscene"), PropertyEditResult::Refused);
    EXPECT_TRUE(Document().GetEnvelope().Includes.empty());
}

TEST_F(PrefabInheritanceTest, AFragmentIsAddedBesideObjectsOfTheScenesOwn)
{
    ASSERT_TRUE(Document().LoadFromSceneText("{ format_version: 3, extends: 'asset://prefabs/guard.sscene', entities: [ { "
                                             "id: '00000000000000c9', components: {} } ] }"));
    ASSERT_EQ(Commit(Card, "includes[0]", "asset://prefabs/lit.sscene"), PropertyEditResult::Applied);
    EXPECT_TRUE(SceneCompositionProblems(Document(), {}).empty()) << "it goes onto the one inherited root";
}

TEST_F(PrefabInheritanceTest, AFragmentForOneOfTwoRootsIsAddedAndThenPointed)
{
    Write("prefabs/pair.sscene", "{ format_version: 3, entities: [ { id: '00000000000000b1', components: {} }, { id: "
                                 "'00000000000000b2', components: {} } ] }");
    ASSERT_TRUE(Document().LoadFromSceneText("{ format_version: 3, extends: 'asset://prefabs/pair.sscene', entities: [] }"));
    ASSERT_EQ(Commit(Card, "includes[0]", "asset://prefabs/lit.sscene"), PropertyEditResult::Applied);
    EXPECT_EQ(SceneCompositionProblems(Document(), {}).size(), 1u) << "which one is not said yet";
    ASSERT_EQ(Commit(Card, "includes[0].onto", "00000000000000b2"), PropertyEditResult::Applied);
    EXPECT_TRUE(SceneCompositionProblems(Document(), {}).empty());
}

TEST_F(PrefabInheritanceTest, AFragmentThatDisagreesWithAnotherIsRefusedUntilTheSceneSaysTheValue)
{
    Write("prefabs/dim.sscene", "{ format_version: 3, abstract: true, entities: [ { id: '00000000000000f2', components: { "
                                "PointLight: { range: 1 } } } ] }");
    ASSERT_EQ(Commit(Card, "includes[0]", "asset://prefabs/lit.sscene"), PropertyEditResult::Applied);
    EXPECT_EQ(Commit(Card, "includes[1]", "asset://prefabs/dim.sscene"), PropertyEditResult::Refused);
    EXPECT_NE(Row(Card, "refusal").Value.find("different values"), std::string::npos);

    SelectTheGuard();
    ASSERT_EQ(Commit(Rows, "PointLight/range", "4"), PropertyEditResult::Applied);
    EXPECT_EQ(Commit(Card, "includes[1]", "asset://prefabs/dim.sscene"), PropertyEditResult::Applied);
    EXPECT_EQ(Held<PointLightComponent>()->Range, 4.0f);
}

TEST_F(PrefabInheritanceTest, AnInheritedBrushIsNotBakedHere)
{
    EditorDocument block(AssetLogging);
    (void)block.GetScene().CreateBrush(Vec3d{}, Vec3d{ 1, 1, 1 });
    ASSERT_TRUE(block.SaveAs((Root / "prefabs/block.sscene").generic_string()));
    Open("{ format_version: 3, extends: 'asset://prefabs/block.sscene', entities: [] }");
    const auto bake = [&](EntityId brush) {
        return MakeBakeBrushToMeshCommand(Document().GetScene(), Document(), Assets.Assets, Assets.Registry, AssetLogging,
                                          brush, Root);
    };
    EXPECT_EQ(bake(Document().GetScene().GetAllEntities().front()), nullptr) << "a patch cannot say the brush is gone";
    EXPECT_NE(bake(Document().GetScene().CreateBrush(Vec3d{ 4, 0, 0 }, Vec3d{ 1, 1, 1 })), nullptr);
}

TEST_F(PrefabInheritanceTest, AComponentIsPutBackOnEachSelectedObjectThatChangedIt)
{
    Write("prefabs/pair.sscene", "{ format_version: 3, entities: [ { id: '00000000000000b1', components: { PointLight: { "
                                 "intensity: 5 } } }, { id: '00000000000000b2', components: { PointLight: { intensity: 6 } } } ] }");
    ASSERT_TRUE(Document().LoadFromSceneText("{ format_version: 3, extends: 'asset://prefabs/pair.sscene', patch: { "
                                             "'00000000000000b2': { PointLight: { intensity: 40 } } }, entities: [] }"));
    std::vector<SelectableRef> both;
    for (const EntityId entity : Document().GetScene().GetAllEntities())
        both.push_back(SelectableRef::EntitySelection(Document().GetRegistry().Id, entity));
    ASSERT_EQ(both.size(), 2u);
    Select(both);
    EXPECT_EQ(Offer(Row(Rows, "PointLight"), "reset"), "Revert component to inherited");
    ASSERT_EQ(Rows.Act("PointLight", "reset", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Offer(Row(Rows, "PointLight"), "reset"), "");
    EXPECT_EQ(Document().ToSceneText().find("patch"), std::string::npos);
}

TEST_F(PrefabInheritanceTest, AChangedNameShownInTheTitleIsPutBackFromItsOwnRow)
{
    Write("prefabs/named.sscene", "{ format_version: 3, entities: [ { id: '00000000000000d1', components: { name: { value: "
                                  "'Guard' } } } ] }");
    Open("{ format_version: 3, extends: 'asset://prefabs/named.sscene', patch: { '00000000000000d1': { name: { value: "
         "'Captain' } } }, entities: [] }");
    Rows.ShowElsewhere({ ResolveComponentTypeId<EntityNameComponent>() });
    EXPECT_EQ(Offer(Row(Rows, "changed/name"), "reset"), "Revert component to inherited");
    ASSERT_EQ(Rows.Act("changed/name", "reset", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Held<EntityNameComponent>()->Value.View(), "Guard");
    EXPECT_EQ(FindProperty(Rows.Nodes(), "changed/name"), nullptr);
}
