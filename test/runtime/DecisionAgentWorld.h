#pragma once

// Agents that decide between two tactics, "act" while eager and "idle", with no game.

#include "CapturedLog.h"

#include <abilities/AbilityGrants.h>
#include <abilities/AbilityKit.h>
#include <abilities/AbilityRegistry.h>
#include <abilities/AbilityRequestQueue.h>
#include <abilities/AbilitySystem.h>
#include <app/GameContexts.h>
#include <assets/runtime/RuntimeAssets.h>
#include <authored/AuthoredApi.h>
#include <authored/AuthoredDataRead.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/LooseFile.h>
#include <core/config/EngineConfig.h>
#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/decision/DecisionAgentSystem.h>
#include <logic/decision/DecisionAllyVocabulary.h>
#include <logic/decision/DecisionVocabulary.h>
#include <navigation/NavAgent.h>
#include <perception/ObservationMemory.h>
#include <perception/ObservationSharing.h>
#include <runtime/RuntimeFrameLoop.h>
#include <spatial/candidates/CandidateEvaluator.h>
#include <world/RuntimeWorld.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

inline constexpr std::string_view kActTactic = "asset://data/test/act.sdata";
inline constexpr std::string_view kIdleTactic = "asset://data/test/idle.sdata";
inline constexpr std::string_view kDecisionPlacePath = "asset://data/test/here.sdata";
inline constexpr std::string_view kActAbility = "asset://abilities/test/act.sdata";
inline constexpr std::string_view kIdleAbility = "asset://abilities/test/idle.sdata";

inline constexpr std::string_view kSquad = "test.squad";

inline constexpr std::uint32_t kWhereItStandsWeighs = kCandidateRunStart + 1;
inline constexpr std::string_view kWhereItStands = R"({
    "generators": [{ "generator": "candidates.generator.points", "arguments": { "slot": "querier" } }],
    "selection": { "mode": "best" } })";

// What the rules read of an agent beside the decision.* queries: numbers the test sets, the same for all.
struct TestMood
{
    float Eager = 1.0f;
    float Near = 0.0f;

    template<float TestMood::* Number>
    static AuthoredQueryStatus Read(const TestMood& self, std::span<const AuthoredValue>, AuthoredValue& result)
    {
        result = AuthoredValue::Float(self.*Number);
        return AuthoredQueryStatus::Value;
    }

    static AuthoredQueryDefinition Describe(std::string name)
    {
        AuthoredQueryDefinition definition;
        definition.Name = std::move(name);
        DataFieldSchema& agent = definition.Arguments.Children.emplace_back();
        agent.Key = "agent";
        agent.Kind = DataFieldKind::Entity;
        definition.Result.Kind = DataFieldKind::Float;
        return definition;
    }
};

inline WorldComponentSchema SealedEmptySchema()
{
    WorldComponentSchema schema;
    schema.Seal();
    return schema;
}

// Empty, or why `json` is no profile.
inline std::string ReadProfile(std::string_view json, DecisionProfile& out)
{
    std::string error;
    EXPECT_TRUE(JsonParse(json)) << json;
    (void)CheckAndReadAuthoredData(*JsonParse(json), out, error, "$");
    return error;
}

struct DecisionAgentWorld
{
    LoggingProvider Logging;
    CapturedLog& Log = Logging.AddSink<CapturedLog>();
    ComponentSerializerRegistry Serializers;
    RuntimeAssets Assets{ Logging, Serializers, RuntimeAssets::ReferenceOnly{} };
    std::filesystem::path PlaceFile;
    std::filesystem::path ActFile;
    std::filesystem::path IdleFile;
    std::vector<std::filesystem::path> OtherFiles;
    EngineConfig Config;
    RuntimeFrameLoop Loop;
    World Entities;
    StoragePartitionSet Partitions;
    DecisionProfile Profile;
    // What those in `OnOtherProfile` have instead.
    DecisionProfile OtherProfile;
    std::vector<EntityId> OnOtherProfile;
    bool ProfileLoaded = true;
    WorldComponentSchema PlaceSchema = SealedEmptySchema();
    std::optional<RuntimeWorld> PlaceRuntime;
    std::optional<CandidateEvaluator> Places;
    TestMood Mood;
    AuthoredQueryRegistry Queries;
    DecisionQueries Decisions{ Entities };
    DecisionAllyQueries Allies{ Entities };
    std::optional<AuthoredQueryDispatcher> Dispatcher;
    std::vector<AuthoredQueryBindingToken> Asked;
    std::optional<AuthoredApiBindings> DecisionsAsked;
    std::optional<AuthoredApiBindings> AlliesAsked;
    std::optional<DecisionAgents> Agents;
    std::uint64_t Tick = 0;
    // How many runs of kWhereItStands a tick may start.
    std::uint32_t PlaceRuns = 4;
    std::vector<EntityId> LeftAlone;
    bool HoldEveryone = false;
    std::vector<std::string> Ended;
    std::vector<EntityId> Stopped;
    std::function<void(EntityId)> WhenChosen;
    AbilityId Act;
    AbilityId Idle;
    // What each new agent may run.
    std::vector<AbilityId> Granted;

    DecisionAgentWorld()
    {
        PlaceFile = TemporaryFile(".here.sdata");
        ActFile = TemporaryFile(".act.sdata");
        IdleFile = TemporaryFile(".idle.sdata");
        LetActRun(kActAbility);
        IdleAlso("");
        RegisterDataFile(kActTactic, ActFile);
        RegisterDataFile(kIdleTactic, IdleFile);
        AddAbilityFile(kActAbility);
        AddAbilityFile(kIdleAbility);

        RegisterAbilityKit(Entities);
        Entities.RegisterComponent<DecisionAgent>();
        Entities.RegisterComponent<ObservationMemory>();
        Entities.RegisterComponent<WorldTransform>();
        Entities.RegisterComponent<ObservationSharing>();
        Entities.RegisterComponent<NavAgent>();
        Partitions.Add(StoragePartitionId::Default());
        AbilityRegistry& abilities = Entities.GetResource<AbilityRegistry>();
        Act = abilities.Define(kActAbility, AbilityDefinition{});
        Idle = abilities.Define(kIdleAbility, AbilityDefinition{});
        Granted = { Act, Idle };
        (void)Entities.GetResource<GameplayTagRegistry>().RegisterTag("test.hostile");
        (void)Entities.GetResource<GameplayTagRegistry>().RegisterTag(kSquad);

        Profile.Name = "chooser";
        Profile.Tactics = { DecisionTacticUse{ .Name = "act", .Tactic = std::string(kActTactic) },
                            DecisionTacticUse{ .Name = "idle", .Tactic = std::string(kIdleTactic) } };
        BindQueries();
        Agents.emplace(
            DecisionAgents::Services{ .Assets = &Assets,
                                      .Queries = &*Dispatcher,
                                      .Candidates = [this] { return Places ? &*Places : nullptr; },
                                      .Log = &Logging.GetLogger<DecisionAgents>() },
            DecisionHooks{ .ProfileOf = [this](const World&, EntityId agent) { return ProfileGivenTo(agent); },
                           .Turn = [this](World&, EntityId agent, float) {
                               if (std::ranges::find(LeftAlone, agent) != LeftAlone.end())
                                   return DecisionTurn::Skip;
                               return HoldEveryone ? DecisionTurn::Hold : DecisionTurn::Decide;
                           },
                           .OptionEnded = [this](World&, EntityId, const DecisionOption& option) {
                               Ended.emplace_back(option.Name);
                           },
                           .OptionChosen = [this](World&, EntityId agent, const DecisionOption&, bool) {
                               if (WhenChosen)
                                   WhenChosen(agent);
                           },
                           .Stopped = [this](World&, EntityId agent) { Stopped.push_back(agent); } });
    }

    ~DecisionAgentWorld()
    {
        std::error_code ec;
        for (const std::filesystem::path& file : { PlaceFile, ActFile, IdleFile })
            std::filesystem::remove(file, ec);
        for (const std::filesystem::path& file : OtherFiles)
            std::filesystem::remove(file, ec);
    }

    [[nodiscard]] const DecisionProfile* ProfileGivenTo(EntityId agent) const
    {
        if (!ProfileLoaded)
            return nullptr;
        return std::ranges::find(OnOtherProfile, agent) != OnOtherProfile.end() ? &OtherProfile : &Profile;
    }

    static std::filesystem::path TemporaryFile(std::string_view extension)
    {
        const std::string test = testing::UnitTest::GetInstance()->current_test_info()->name();
        return std::filesystem::temp_directory_path() / ("sencha_decision_" + test + std::string(extension));
    }

    static void WriteDataFile(const std::filesystem::path& file, std::string_view type, std::string_view data)
    {
        std::ofstream(file, std::ios::trunc) << std::format(R"({{"type":"{}","version":1,"data":{}}})", type, data);
    }

    // What "act" runs while eager; `also` is more of its tactic, each member after a comma.
    void LetActRun(std::string_view ability, std::string_view also = "")
    {
        WriteTactic(kActTactic, ActFile,
                    std::format(R"({{ "ability": "{}", "needs": [ {{ "query": "test.eager", "require": {{ "min": 1 }} }} ]{} }})",
                                ability, also));
    }
    void ActAlso(std::string_view also) { LetActRun(kActAbility, also); }
    void IdleAlso(std::string_view also)
    {
        WriteTactic(kIdleTactic, IdleFile, std::format(R"({{ "ability": "{}"{} }})", kIdleAbility, also));
    }

    void RegisterDataFile(std::string_view path, const std::filesystem::path& file)
    {
        EXPECT_TRUE(Assets.Registry.Register(AssetRecord{ .Type = AssetType::Data,
                                                          .SourceKind = AssetSourceKind::File,
                                                          .Path = std::string(path),
                                                          .Content = LooseFile(file.generic_string()) }));
    }

    void WritePlace(std::string_view evaluation) const
    {
        WriteDataFile(PlaceFile, "candidates.evaluation", evaluation);
    }

    void AddDataFile(std::string_view path, std::string_view type, std::string_view data)
    {
        const std::filesystem::path& file =
            OtherFiles.emplace_back(TemporaryFile("." + std::to_string(OtherFiles.size()) + ".sdata"));
        WriteDataFile(file, type, data);
        RegisterDataFile(path, file);
    }

    // For the tactics that name it to load; what it does is the World's AbilityRegistry's to say.
    void AddAbilityFile(std::string_view path)
    {
        AddDataFile(path, "ability.definition", R"({ "phases": [ { "key": "run", "then": [ { "key": "done", "to": "end" } ] } ] })");
    }

    // "act" and "idle" then last until something cancels them, rather than being refused for want of a phase.
    void LetAbilitiesLast()
    {
        AbilityDefinition lasting;
        lasting.Phases.emplace_back();
        for (const std::string_view ability : { kActAbility, kIdleAbility })
            (void)Entities.GetResource<AbilityRegistry>().Define(ability, lasting);
    }

    // As a saved edit of the file reaches a running game.
    void EditTactic(std::string_view path, std::string_view tactic)
    {
        const DataAssetCompileResult compiled = Assets.DataTypes.Find("decision.tactic")->Compile(*JsonParse(tactic));
        ASSERT_TRUE(compiled.IsValid()) << compiled.Error;
        ASSERT_TRUE(Assets.DataAssets.ReloadInPlace(path, "decision.tactic", compiled.Value));
    }

    // "act" goes where `evaluation` says, a place spent on arrival, so it wants a place run every decision.
    void ActWherePlaced(std::string_view evaluation = kWhereItStands, std::string_view also = "")
    {
        RunPlaces(evaluation);
        ActAlso(std::format(R"(, "position": "{}", "replace_on_arrival": true{})", kDecisionPlacePath, also));
    }

    // kDecisionPlacePath holds `evaluation`, and there is something to run it.
    void RunPlaces(std::string_view evaluation)
    {
        WritePlace(evaluation);
        RegisterDataFile(kDecisionPlacePath, PlaceFile);
        PlaceRuntime.emplace(PlaceSchema);
        Places.emplace(*PlaceRuntime, Assets.CandidateOperations);
    }

    EntityId Agent()
    {
        const EntityId entity = Entities.CreateEntity();
        Entities.AddComponent<DecisionAgent>(entity, DecisionAgent{});
        Entities.AddComponent<ObservationMemory>(entity, ObservationMemory{});
        Entities.AddComponent<WorldTransform>(entity, WorldTransform{ Transform3f::Identity() });
        Entities.AddComponent<AbilityGrants>(entity, AbilityGrants{});
        for (const AbilityId ability : Granted)
            (void)GrantAbility(Entities, entity, ability, AbilityGrantKind::Authored, kAbilityNoGrantEntry);
        return entity;
    }

    [[nodiscard]] const DecisionAgent& StateOf(EntityId agent) const { return *Entities.TryGet<DecisionAgent>(agent); }

    void Step(int ticks = 1)
    {
        for (int i = 0; i < ticks; ++i)
        {
            Entities.GetResource<AbilityRequestQueue>().Pending.clear();
            Decide();
        }
    }

    // As Step, with the ability system starting what the agents ask for.
    void StepWithAbilities(int ticks)
    {
        for (int i = 0; i < ticks; ++i)
        {
            Decide();
            RunAbilityPass(Entities, AbilityHost{}, FixedSimTime{ .TickIndex = Tick });
        }
    }

    // Ends the ability the agent runs, as a phase that is over does, without a decision.
    void EndAbility(EntityId agent)
    {
        Entities.GetResource<AbilityRequestQueue>().Push(
            { .Kind = AbilityRequestKind::Cancel, .Actor = agent, .Ability = StateOf(agent).Running, .Instigator = agent });
        RunAbilityPass(Entities, AbilityHost{}, FixedSimTime{ .TickIndex = Tick });
    }

    [[nodiscard]] bool Requested(AbilityId ability) const
    {
        return std::ranges::any_of(Entities.TryGetResource<AbilityRequestQueue>()->Pending, [&](const AbilityRequest& request) {
            return request.Kind == AbilityRequestKind::Activate && request.Ability == ability;
        });
    }

private:
    // To the file, and as an edit once the game has loaded it.
    void WriteTactic(std::string_view path, const std::filesystem::path& file, std::string_view tactic)
    {
        WriteDataFile(file, "decision.tactic", tactic);
        if (Assets.DataAssets.Find(path).IsValid())
            EditTactic(path, tactic);
    }

    void BindQueries()
    {
        AuthoredQueryRegistrationScope scope(Queries, "test");
        (void)scope.Declare(TestMood::Describe("test.eager"));
        (void)scope.Declare(TestMood::Describe("test.near"));
        DeclareAuthoredApi<DecisionQueries>(nullptr, &scope);
        DeclareAuthoredApi<DecisionAllyQueries>(nullptr, &scope);
        EXPECT_TRUE(scope.Commit());
        Dispatcher.emplace(Queries);
        Asked.push_back(Dispatcher->Bind<&TestMood::Read<&TestMood::Eager>>(Queries.Find("test.eager"), Mood));
        Asked.push_back(Dispatcher->Bind<&TestMood::Read<&TestMood::Near>>(Queries.Find("test.near"), Mood));
        DecisionsAsked.emplace(BindAuthoredApi(nullptr, &*Dispatcher, Decisions));
        AlliesAsked.emplace(BindAuthoredApi(nullptr, &*Dispatcher, Allies));
    }

    void Decide()
    {
        FixedLogicContext ctx{ .Config = Config, .Runtime = Loop, .Time = FixedSimTime{ .TickIndex = ++Tick },
                               .Entities = Entities, .Partitions = Partitions };
        Agents->Run(ctx, DecisionRunSettings{ .PlaceWork = PlaceRuns * kWhereItStandsWeighs });
    }
};

inline void JoinSquad(DecisionAgentWorld& world, EntityId entity)
{
    if (!world.Entities.HasComponent<GameplayTagContainer>(entity))
        world.Entities.AddComponent<GameplayTagContainer>(entity, GameplayTagContainer{});
    const GameplayTagId squad = world.Entities.GetResource<GameplayTagRegistry>().FindTag(kSquad);
    (void)world.Entities.TryGet<GameplayTagContainer>(entity)->Grant(squad);
}

inline std::vector<EntityId> SquadAgents(DecisionAgentWorld& world, int count)
{
    std::vector<EntityId> agents;
    for (int i = 0; i < count; ++i)
    {
        const EntityId agent = agents.emplace_back(world.Agent());
        JoinSquad(world, agent);
        world.Entities.AddComponent<ObservationSharing>(agent, ObservationSharing{ .Group = kSquad });
    }
    return agents;
}

inline int Acting(DecisionAgentWorld& world, std::span<const EntityId> agents)
{
    return static_cast<int>(std::ranges::count_if(agents, [&](EntityId agent) {
        return std::as_const(world.Entities).TryGet<DecisionAgent>(agent)->Option == 0u;
    }));
}
