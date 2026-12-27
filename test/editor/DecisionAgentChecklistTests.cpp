// What an enemy still needs for its decision profile to work on it, said beside its components with the edit that
// gives it, and reported once for each prefab.

#include "../support/LooseContent.h"
#include "../support/NavigationSettingsFixture.h"
#include "WorkspaceFixture.h"

#include "authoring/ComponentPropertySource.h"
#include "data/DataDocumentStore.h"
#include "document/EntityNameComponent.h"
#include "documents/DocumentSourceSet.h"
#include "properties/PropertyTree.h"
#include "workspace/DecisionAgentChecklist.h"

#include <abilities/AbilityGrants.h>
#include <abilities/AbilityRegistry.h>
#include <assets/data/DataAssetHandle.h>
#include <assets/runtime/RuntimeAssets.h>
#include <authored/AuthoredDataRead.h>
#include <core/serialization/FourCC.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/decision/DecisionProfile.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/MovementTuning.h>
#include <navigation/NavAgent.h>
#include <perception/ObservationSharing.h>
#include <spatial/sight/SightComponents.h>
#include <world/ComponentAssetOwnership.h>
#include <world/serialization/ComponentSerializer.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

// Stands for a game's own component that hands an entity its decision profile.
struct ProfiledProbe
{
    DataAssetHandle Mind;
};

template <>
struct TypeSchema<ProfiledProbe>
{
    static constexpr std::string_view Name = "ProfiledProbe";
    static constexpr std::uint32_t SceneChunkId = MakeFourCC('P', 'R', 'F', 'P');
    static auto Fields() { return std::tuple{ MakeField("mind", &ProfiledProbe::Mind).AsDataAsset("test.agent") }; }
};

template <>
struct ComponentTraits<ProfiledProbe> : SchemaAssetOwnership<ProfiledProbe>
{
};

namespace
{
constexpr std::string_view kHunter = "asset://data/hunter.sdata";
constexpr std::string_view kHit = "asset://data/hit.sdata";
const std::string kPrefab = "asset://hunter.sscene";

// A base, so that the level lets go of its assets before they go.
class HunterContent
{
protected:
    HunterContent()
    {
        RegisterDocumentSerializers();
        if (EditorSceneSerializers().FindByType(ResolveComponentTypeId<ProfiledProbe>()) == nullptr)
            (void)EditorSceneSerializers().Register(std::make_unique<ComponentSerializer<ProfiledProbe>>());

        DataSchema agents;
        agents.TypeName = "test.agent";
        AuthoredValueTraits<DecisionProfile>::Describe(agents.Root);
        EXPECT_TRUE(Assets.DataSchemas.Register(std::move(agents)));
        EXPECT_TRUE(Assets.DataTypes.Register(
            { .Name = "test.agent",
              .Compile = [](const JsonValue&) { return DataAssetCompileResult{ std::make_shared<int>(0), {}, {} }; } }));

        WriteTestNavigationSettings(Root);
        Write("hit.sdata", R"({ "type": "ability.definition", "version": 1, "data": {
            "phases": [ { "key": "p_hit", "then": [ { "key": "t_end", "to": "end" } ] } ] } })");
        Write("strike.sdata", R"({ "type": "decision.tactic", "version": 1, "data": { "ability": "asset://data/hit.sdata" } })");
        Write("surround.sdata", R"({ "type": "decision.tactic", "version": 1, "data": { "ability": "asset://data/hit.sdata",
            "claim": { "tag": "test.claim" } } })");
        Write("hunter.sdata", Hunting("asset://data/strike.sdata"));
        Scan();
    }

    ~HunterContent()
    {
        Sources.DiscardAll();
        std::error_code ec;
        std::filesystem::remove_all(Root, ec);
    }

    static std::string Hunting(std::string_view tactic)
    {
        return std::string(R"({ "type": "test.agent", "version": 1, "data": { "name": "hunter", "hostile": "test.hostile",
            "tactics": [ { "name": "strike", "tactic": ")") + std::string(tactic) + R"(" } ] } })";
    }

    void Write(const std::string& name, std::string_view text) const
    {
        std::ofstream(Root / "data" / name, std::ios::trunc) << text;
    }
    void Scan() { (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds()); }

    std::filesystem::path Root =
        std::filesystem::temp_directory_path() / ("sencha_agent_checklist_" + std::to_string(std::random_device{}()));
    LoggingProvider AssetLogging;
    RuntimeAssets Assets{ AssetLogging, EditorSceneSerializers() };
    DocumentSourceSet Sources;
    DataDocumentStore Data{ Assets, Sources };
};

class DecisionAgentChecklistTest : protected HunterContent, public WorkspaceTest
{
protected:
    void SetUp() override
    {
        WorkspaceTest::SetUp();
        Workspace.World.SetContentRoots({ Root });
        Workspace.World.SetAssetEnvironment(Assets);
        for (const std::string_view tag : { "test.hostile", "test.decoy", "test.claim", "test.squad", "navigation.profile.humanoid" })
            ASSERT_TRUE(Entities().GetResource<GameplayTagRegistry>().RegisterTag(tag).has_value()) << tag;
        Hunter = Bare();
        Give<SightSensor>();
        Give<AbilityGrants>();
        ASSERT_EQ(Rows.Act(Rows.AdapterKeyOf(ResolveComponentTypeId<AbilityGrants>(), "abilities"), "grant", kHit),
                  PropertyEditResult::Applied);
    }

    ::World& Entities() { return Scene().GetRegistry().Components; }
    GameplayTagId Tag(std::string_view name) { return Entities().GetResource<GameplayTagRegistry>().FindTag(name); }

    // An entity with the hunter's profile and nothing else, selected.
    EntityId Bare()
    {
        const EntityId entity = Scene().CreateEntity(Vec3d::Zero());
        Entities().TryGet<EntityNameComponent>(entity)->Value = InlineString<64>("Hunter");
        SelectEntity(entity);
        Give<ProfiledProbe>();
        Put<ProfiledProbe>("mind", kHunter);
        return entity;
    }
    // To the selected entity, as its component sheet does.
    template <typename Component>
    void Give()
    {
        const IComponentSerializer* serializer = EditorSceneSerializers().FindByType(ResolveComponentTypeId<Component>());
        ASSERT_NE(serializer, nullptr);
        ASSERT_EQ(Rows.Act("components", "add", serializer->JsonKey()), PropertyEditResult::Applied) << serializer->JsonKey();
    }
    template <typename Component>
    void Put(std::string_view field, std::string_view value)
    {
        ASSERT_EQ(Rows.CommitEdit(Rows.KeyOf(ResolveComponentTypeId<Component>(), field), value), PropertyEditResult::Applied)
            << field;
    }

    std::vector<std::string> Keys() const
    {
        std::vector<std::string> keys;
        for (const PropertyNode& node : List.Nodes())
            keys.push_back(node.Key);
        return keys;
    }
    // What a row can be told to do, by the names of its buttons.
    std::vector<PropertyVerb> Verbs(std::string_view key) const
    {
        const std::vector<PropertyNode> nodes = List.Nodes();
        const PropertyNode* row = FindProperty(nodes, key);
        EXPECT_NE(row, nullptr) << key;
        return row != nullptr ? row->Descriptor.Verbs : std::vector<PropertyVerb>{};
    }
    // An enemy with the hunter's profile and nothing else, the only thing in its file.
    void SavePrefab()
    {
        EditorDocument prefab(Logging);
        prefab.SetContentRoots({ Root });
        prefab.SetAssetEnvironment(Assets);
        const EntityId entity = prefab.GetScene().CreateEntity(Vec3d::Zero());
        prefab.GetScene().GetRegistry().Components.AddComponent(entity, *Entities().TryGet<ProfiledProbe>(Hunter));
        ASSERT_TRUE(prefab.SaveAs((Root / "hunter.sscene").generic_string()));
    }
    void GiveThePrefabEyes()
    {
        EditorDocument prefab(Logging);
        prefab.SetContentRoots({ Root });
        prefab.SetAssetEnvironment(Assets);
        ASSERT_TRUE(prefab.Load((Root / "hunter.sscene").generic_string()));
        const std::span<const EntityId> all = prefab.GetScene().GetAllEntities();
        ASSERT_EQ(all.size(), 1u);
        prefab.GetScene().GetRegistry().Components.AddComponent(all.front(), SightSensor{});
        ASSERT_TRUE(prefab.Save());
    }
    std::vector<std::string> Reported()
    {
        std::vector<std::string> messages;
        for (const Problem& problem : List.Problems({}))
            messages.push_back(problem.Message);
        return messages;
    }

    ComponentPropertySource Rows{ Workspace.World, Workspace.Selection, Commands, Workspace.Affordances->Registry() };
    DecisionAgentChecklist List{ Workspace, Rows, Assets, Data };
    EntityId Hunter;
};

using Strings = std::vector<std::string>;
} // namespace

TEST_F(DecisionAgentChecklistTest, AnEntityWithAllItsProfileUsesSaysSoAndIsNoProblem)
{
    EXPECT_EQ(Keys(), Strings{ "nothing" });
    EXPECT_TRUE(Reported().empty()) << Reported().front();
}

TEST_F(DecisionAgentChecklistTest, AnEntityThatTakesNoProfileHasNoList)
{
    SelectEntity(Scene().CreateEntity(Vec3d::Zero()));
    EXPECT_TRUE(Keys().empty());
}

TEST_F(DecisionAgentChecklistTest, ABareEntityIsMadeReadyByTheListsOwnButtonsEachUndoneInOneStep)
{
    const EntityId bare = Bare();
    ASSERT_EQ(Keys(), (Strings{ "senses", "component.sencha.ability_grants" }));
    ASSERT_EQ(Verbs("senses").size(), 2u) << "eyes or ears";

    ASSERT_EQ(List.Act("senses", Verbs("senses").front().Id, {}), PropertyEditResult::Applied);
    EXPECT_TRUE(Entities().HasComponent<SightSensor>(bare));
    Commands.Undo();
    EXPECT_FALSE(Entities().HasComponent<SightSensor>(bare));
    EXPECT_EQ(Keys().front(), "senses") << "the list did not follow an undo";
    Commands.Redo();

    const std::string grants = "component.sencha.ability_grants";
    ASSERT_EQ(List.Act(grants, Verbs(grants).front().Id, {}), PropertyEditResult::Applied);
    const std::string hit = "ability." + std::string(kHit);
    ASSERT_EQ(Keys(), Strings{ hit });
    ASSERT_EQ(List.Act(hit, Verbs(hit).front().Id, {}), PropertyEditResult::Applied);
    EXPECT_TRUE(IsAbilityGranted(Entities(), bare, Entities().GetResource<AbilityRegistry>().Find(kHit)));
    EXPECT_EQ(Keys(), Strings{ "nothing" });
    Commands.Undo();
    EXPECT_EQ(Keys(), Strings{ hit });
}

TEST_F(DecisionAgentChecklistTest, EyesThatLookForSomethingElseAreTurnedToWhatItHunts)
{
    Put<SightSensor>("looks_for", "test.decoy");
    ASSERT_EQ(Keys(), Strings{ "sight" });
    ASSERT_EQ(List.Act("sight", Verbs("sight").front().Id, {}), PropertyEditResult::Applied);
    EXPECT_EQ(Entities().TryGet<SightSensor>(Hunter)->LooksFor, Tag("test.hostile"));
    EXPECT_EQ(Keys(), Strings{ "nothing" });
}

TEST_F(DecisionAgentChecklistTest, AWalkerIsGivenOneOfTheProjectsBuildProfiles)
{
    AbilityDefinition walks;
    walks.ActorComponents = { "sencha.navigation.agent" };
    (void)Entities().GetResource<AbilityRegistry>().Define(kHit, walks);
    const std::string agent = "component.sencha.navigation.agent";
    ASSERT_EQ(Keys(), Strings{ agent });
    ASSERT_EQ(List.Act(agent, Verbs(agent).front().Id, {}), PropertyEditResult::Applied);

    ASSERT_EQ(Keys(), Strings{ "build_profile" });
    const std::vector<PropertyVerb> verbs = Verbs("build_profile");
    ASSERT_EQ(verbs.front().Choices, Strings{ "navigation.profile.humanoid" });
    ASSERT_EQ(List.Act("build_profile", verbs.front().Id, verbs.front().Choices.front()), PropertyEditResult::Applied);
    EXPECT_EQ(Entities().TryGet<NavAgent>(Hunter)->Profile.View(), "navigation.profile.humanoid");
    EXPECT_EQ(Keys(), Strings{ "nothing" });
}

TEST_F(DecisionAgentChecklistTest, AProfileThatComesToClaimAsksForAGroupItsOwnTagsOfferedFirst)
{
    ASSERT_EQ(Keys(), Strings{ "nothing" });
    std::string error;
    DataDocument* document = Data.Open(kHunter, error);
    ASSERT_NE(document, nullptr) << error;
    Write("hunter.sdata", Hunting("asset://data/surround.sdata"));
    ASSERT_TRUE(Data.Reload(*document, error)) << error;
    ASSERT_EQ(Keys(), Strings{ "group" }) << "the list did not follow the profile";

    ASSERT_EQ(List.Act("group", Verbs("group").front().Id, {}), PropertyEditResult::Applied);
    if (!Entities().HasComponent<GameplayTagContainer>(Hunter))
        Give<GameplayTagContainer>();
    Entities().TryGet<GameplayTagContainer>(Hunter)->Grant(Tag("test.squad"));
    const std::vector<PropertyVerb> verbs = Verbs("group");
    ASSERT_FALSE(verbs.front().Choices.empty());
    EXPECT_EQ(verbs.front().Choices.front(), "test.squad");
    ASSERT_EQ(List.Act("group", verbs.front().Id, "test.squad"), PropertyEditResult::Applied);
    EXPECT_EQ(Entities().TryGet<ObservationSharing>(Hunter)->Group.View(), "test.squad");
    EXPECT_EQ(Keys(), Strings{ "nothing" });
}

TEST_F(DecisionAgentChecklistTest, AnEntityWithNoProfileChosenOrOneThatDoesNotReadSaysWhy)
{
    Write("hunter.sdata", Hunting("asset://data/nowhere.sdata"));
    EXPECT_EQ(Keys(), Strings{ "profile" });
    ASSERT_EQ(Reported().size(), 1u);
    EXPECT_NE(Reported().front().find("nowhere.sdata"), std::string::npos) << Reported().front();

    SelectEntity(Scene().CreateEntity(Vec3d::Zero()));
    Give<ProfiledProbe>();
    EXPECT_EQ(Keys(), Strings{ "profile" });
    EXPECT_EQ(Reported().size(), 1u) << "a field left empty is no mistake";
}

TEST_F(DecisionAgentChecklistTest, AMoverWithNoMovementProfileIsOfferedOneButIsNoProblem)
{
    Give<CharacterMovement>();
    EXPECT_EQ(Keys(), (Strings{ "nothing", "movement" }));
    EXPECT_TRUE(Reported().empty());
    ASSERT_EQ(List.Act("movement", Verbs("movement").front().Id, {}), PropertyEditResult::Applied);
    EXPECT_TRUE(Entities().HasComponent<MovementTuningSource>(Hunter));
    EXPECT_TRUE(Verbs("movement").empty()) << "the project has none to choose";
}

TEST_F(DecisionAgentChecklistTest, WhatAPrefabLacksIsReportedOnceHoweverOftenItIsPlaced)
{
    SavePrefab();
    for (int i = 0; i < 2; ++i)
        ASSERT_TRUE(Workspace.ActiveDocument().PlaceSceneInstance(kPrefab, Transform3f::Identity()).IsValid());
    EXPECT_EQ(Reported().size(), 2u) << "its senses and its grants, once each";

    (void)Bare();
    const std::vector<Problem> problems = List.Problems({});
    EXPECT_EQ(problems.size(), 4u) << "an entity of the level's own speaks for itself";
    EXPECT_TRUE(std::ranges::all_of(problems, [](const Problem& problem) { return !problem.Location.empty(); }));
}

TEST_F(DecisionAgentChecklistTest, APrefabMendedInItsOwnFileIsNoLongerReportedWhereItIsPlaced)
{
    SavePrefab();
    ASSERT_TRUE(Workspace.ActiveDocument().PlaceSceneInstance(kPrefab, Transform3f::Identity()).IsValid());
    ASSERT_EQ(Reported().size(), 2u);
    GiveThePrefabEyes();
    ASSERT_TRUE(Workspace.ActiveDocument().ReloadDependentSources(std::array{ kPrefab }));
    EXPECT_EQ(Reported().size(), 1u) << "its grants alone";
}

TEST_F(DecisionAgentChecklistTest, AnAbilityMadeSinceTheLevelOpenedIsSaidToBeUndefined)
{
    Write("new_hit.sdata", R"({ "type": "ability.definition", "version": 1, "data": {
        "phases": [ { "key": "p_hit", "then": [ { "key": "t_end", "to": "end" } ] } ] } })");
    Write("strike.sdata", R"({ "type": "decision.tactic", "version": 1, "data": { "ability": "asset://data/new_hit.sdata" } })");
    Scan();
    ASSERT_EQ(Keys(), Strings{ "ability.asset://data/new_hit.sdata" });
    EXPECT_TRUE(Verbs("ability.asset://data/new_hit.sdata").empty());
}
