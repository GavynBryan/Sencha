#pragma once

// Agents that decide from a table of two options, "act" while eager and "idle", with no game.

#include "CapturedLog.h"

#include <abilities/AbilityGrants.h>
#include <abilities/AbilityKit.h>
#include <abilities/AbilityRegistry.h>
#include <abilities/AbilityRequestQueue.h>
#include <abilities/AbilitySystem.h>
#include <app/GameContexts.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/LooseFile.h>
#include <core/config/EngineConfig.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/decision/DecisionAgentSystem.h>
#include <logic/selection/SelectionTableData.h>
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
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

inline constexpr std::string_view kDecisionTablePath = "asset://data/test/choose.sdata";
inline constexpr std::string_view kDecisionPlacePath = "asset://data/test/here.sdata";
inline constexpr std::string_view kActAbility = "asset://abilities/test/act.sdata";
inline constexpr std::string_view kIdleAbility = "asset://abilities/test/idle.sdata";

inline constexpr std::string_view kActOrIdleTable = R"({
    "name": "choose", "inputs": ["eager"],
    "options": [
        { "name": "act", "considerations": [ { "input": "eager", "require": { "min": 1 } } ] },
        { "name": "idle" } ] })";

inline constexpr std::uint32_t kWhereItStandsWeighs = kCandidateRunStart + 1;
inline constexpr std::string_view kWhereItStands = R"({
    "slots": [{ "name": "self" }],
    "generators": [{ "generator": "candidates.generator.points", "arguments": { "slot": "self" } }],
    "selection": { "mode": "best" } })";

inline WorldComponentSchema SealedEmptySchema()
{
    WorldComponentSchema schema;
    schema.Seal();
    return schema;
}

struct DecisionAgentWorld
{
    LoggingProvider Logging;
    CapturedLog& Log = Logging.AddSink<CapturedLog>();
    ComponentSerializerRegistry Serializers;
    RuntimeAssets Assets{ Logging, Serializers, RuntimeAssets::ReferenceOnly{} };
    std::filesystem::path TableFile;
    std::filesystem::path PlaceFile;
    EngineConfig Config;
    RuntimeFrameLoop Loop;
    World Entities;
    StoragePartitionSet Partitions;
    DecisionProfile Profile;
    bool ProfileLoaded = true;
    WorldComponentSchema PlaceSchema = SealedEmptySchema();
    std::optional<RuntimeWorld> PlaceRuntime;
    std::optional<CandidateEvaluator> Places;
    std::optional<DecisionAgents> Agents;
    float Eager = 1.0f;
    std::uint64_t Tick = 0;
    // How many runs of kWhereItStands a tick may start.
    std::uint32_t PlaceRuns = 4;
    std::vector<EntityId> LeftAlone;
    bool HoldEveryone = false;
    std::vector<std::string> Ended;
    AbilityId Act;
    AbilityId Idle;
    // What each new agent may run.
    std::vector<AbilityId> Granted;

    explicit DecisionAgentWorld(std::string_view table = kActOrIdleTable)
    {
        RegisterSelectionTableData(Assets.DataTypes, Assets.DataSchemas);
        TableFile = TemporaryFile(".sdata");
        PlaceFile = TemporaryFile(".here.sdata");
        WriteTable(table);
        RegisterDataFile(kDecisionTablePath, TableFile);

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

        Profile.Table = std::string(kDecisionTablePath);
        Profile.Options = { DecisionOptionPlan{ .Option = "act", .Ability = std::string(kActAbility) },
                            DecisionOptionPlan{ .Option = "idle", .Ability = std::string(kIdleAbility) } };
        Agents.emplace(
            DecisionAgents::Services{ .Assets = &Assets,
                                      .Candidates = [this] { return Places ? &*Places : nullptr; },
                                      .Log = &Logging.GetLogger<DecisionAgents>() },
            DecisionHooks{ .ProfileOf = [this](const World&, EntityId) { return ProfileLoaded ? &Profile : nullptr; },
                           .Turn = [this](World&, EntityId agent, float) {
                               if (std::ranges::find(LeftAlone, agent) != LeftAlone.end())
                                   return DecisionTurn::Skip;
                               return HoldEveryone ? DecisionTurn::Hold : DecisionTurn::Decide;
                           },
                           .OptionEnded = [this](World&, EntityId, std::string_view option) {
                               Ended.emplace_back(option);
                           } });
        Agents->RegisterInput("eager", [this](const DecisionMoment&) { return Eager; });
    }

    ~DecisionAgentWorld()
    {
        std::error_code ec;
        std::filesystem::remove(TableFile, ec);
        std::filesystem::remove(PlaceFile, ec);
    }

    static std::filesystem::path TemporaryFile(std::string_view extension)
    {
        const std::string test = testing::UnitTest::GetInstance()->current_test_info()->name();
        return std::filesystem::temp_directory_path() / ("sencha_decision_" + test + std::string(extension));
    }

    void WriteTable(std::string_view table) const
    {
        std::ofstream(TableFile, std::ios::trunc) << R"({"type":"selection.table","version":1,"data":)" << table << "}";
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
        std::ofstream(PlaceFile, std::ios::trunc) << R"({"type":"candidates.evaluation","version":1,"data":)" << evaluation
                                                  << "}";
    }

    // "act" goes where `evaluation` says, a place spent on arrival, so it wants a place run every decision.
    void ActWherePlaced(std::string_view evaluation = kWhereItStands)
    {
        WritePlace(evaluation);
        RegisterDataFile(kDecisionPlacePath, PlaceFile);
        Profile.Options[0].Position = std::string(kDecisionPlacePath);
        Profile.Options[0].ReplaceOnArrival = true;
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

    [[nodiscard]] bool Requested(AbilityId ability) const
    {
        return std::ranges::any_of(Entities.TryGetResource<AbilityRequestQueue>()->Pending, [&](const AbilityRequest& request) {
            return request.Kind == AbilityRequestKind::Activate && request.Ability == ability;
        });
    }

private:
    void Decide()
    {
        FixedLogicContext ctx{ .Config = Config, .Runtime = Loop, .Time = FixedSimTime{ .TickIndex = ++Tick },
                               .Entities = Entities, .Partitions = Partitions };
        Agents->Run(ctx, DecisionRunSettings{ .PlaceWork = PlaceRuns * kWhereItStandsWeighs });
    }
};
