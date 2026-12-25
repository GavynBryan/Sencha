#pragma once

#include "CapturedLog.h"

#include <app/EngineVocabulary.h>
#include <assets/data/DataAssetCache.h>
#include <assets/data/DataAssetTypeRegistry.h>
#include <authored/AuthoredEventDispatcher.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <core/metadata/DataSchemaFields.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/graph/LogicGraphCompiler.h>
#include <logic/graph/LogicGraphDesc.h>
#include <logic/steps/LogicStepRun.h>
#include <physics/components/Collider.h>
#include <physics/components/PhysicsJoint.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

inline bool Says(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

// A World that knows the engine's words and three of its own, and the logic graphs loaded into it:
// test.open opens a target and answers it, or refuses; test.keep holds one; test.ready asks about one.

enum class TestOpenRefusal : std::uint8_t
{
    None,
    Busy,
    Locked,
};

template <>
struct EnumSchema<TestOpenRefusal>
{
    static constexpr std::array Values = {
        EnumValue{ TestOpenRefusal::None, "none" },
        EnumValue{ TestOpenRefusal::Busy, "busy" },
        EnumValue{ TestOpenRefusal::Locked, "locked" },
    };
};

struct TestOpened
{
    EntityId Target;
    double Amount = 0.0;
};

class TestDoors
{
public:
    VerbAnswer Answer;
    std::vector<TestOpened> Opened;
    std::function<void(EntityId)> WhenOpened;
    AuthoredQueryStatus Known = AuthoredQueryStatus::Value;
    bool Ready = true;

    VerbAnswer Invoke(const VerbInvocation& invocation)
    {
        if (!Answer.Accepted())
            return Answer;
        TestOpened& opened = Opened.emplace_back();
        (void)invocation.Arguments->TryGetEntity(0, opened.Target);
        (void)invocation.Arguments->TryGetFloat(1, opened.Amount);
        if (invocation.Result != nullptr)
            *invocation.Result = AuthoredValue::Entity(opened.Target);
        if (WhenOpened)
            WhenOpened(EntityId(opened.Target));
        return {};
    }

    static AuthoredQueryStatus IsReady(const TestDoors& self, std::span<const AuthoredValue>, AuthoredValue& result)
    {
        result = AuthoredValue::Bool(self.Ready);
        return self.Known;
    }
};

class LogicGraphWorld
{
public:
    // In `host`, or in a World of its own.
    explicit LogicGraphWorld(World* host = nullptr)
        : Entities(host != nullptr ? *host : Own.emplace())
    {
        Entities.RegisterComponent<Collider>();
        Entities.RegisterComponent<PhysicsJoint>();
        InstallAuthoredVocabulary(Entities);
        EXPECT_TRUE(InstallEngineVocabulary(Entities));
        DeclareTestWords();
        RegisterLogicGraphData(Types, Schemas);
        for (const std::string_view tag : { "Test.Red", "Encounter.Done", "Puzzle.Solved", "Lift.Stop", "Storm.Calm" })
            (void)Tags.RegisterTag(tag);
        Verbs.emplace(*FindVerbRegistry(Entities));
        Queries.emplace(*FindAuthoredQueryRegistry(Entities));
        Events.emplace(*FindAuthoredEventRegistry(Entities), Logging.GetLogger<AuthoredEventDispatcher>());
        Open = Verbs->Bind(Verbs->Registry().Find("test.open"), Doors);
        Ready = Queries->Bind<&TestDoors::IsReady>(FindAuthoredQueryRegistry(Entities)->Find("test.ready"), Doors);
    }

    // Reads the asset as the loader does, in place of one read before. Answers why it could not, or nothing.
    std::string Load(std::string_view path, std::string_view text)
    {
        const std::optional<JsonValue> data = JsonParse(text);
        if (!data)
            return "not JSON";
        DataAssetCompileResult read = Types.Find(kLogicGraphType)->Compile(*data);
        if (read.Value == nullptr)
            return read.Error;
        if (!Data.ReloadInPlace(path, kLogicGraphType, read.Value))
            (void)Data.Register(path, std::string(kLogicGraphType), read.Value);
        return {};
    }

    // Stands in for an asset the graphs only name.
    void Pretend(std::string_view path, std::string_view type)
    {
        (void)Data.Register(path, std::string(type), std::make_shared<const int>(0));
    }

    CompiledLogicGraph Compile(std::string_view path, std::span<const AuthoredParameterValue> given = {})
    {
        CompiledLogicGraph graph;
        Errors.clear();
        const bool ok = CompileLogicGraph(path, given, LogicStepEnvironmentOf(Entities, nullptr, &Data), graph, Errors);
        EXPECT_EQ(ok, Errors.empty());
        return graph;
    }

    // Whether one of the problems says `text`.
    [[nodiscard]] bool Reported(std::string_view text) const
    {
        return std::ranges::any_of(Errors, [&](const std::string& error) { return Says(error, text); });
    }

    LoggingProvider Logging;
    CapturedLog& Log = Logging.AddSink<CapturedLog>();
    std::optional<World> Own;
    World& Entities;
    GameplayTagRegistry& Tags = Entities.EnsureResource<GameplayTagRegistry>();
    DataAssetTypeRegistry Types;
    DataSchemaRegistry Schemas;
    DataAssetCache Data;
    TestDoors Doors;
    std::optional<VerbDispatcher> Verbs;
    std::optional<AuthoredQueryDispatcher> Queries;
    std::optional<AuthoredEventDispatcher> Events;
    VerbBindingToken Open;
    AuthoredQueryBindingToken Ready;
    std::vector<std::string> Errors;

private:
    void DeclareTestWords()
    {
        const DataFieldSchema target = MakeDataField(DataFieldKind::Entity, "target", "Target");
        DataFieldSchema amount = MakeOptionalDataField(DataFieldKind::Float, "amount", "Amount");
        amount.Default = 1.0;

        VerbRegistrationScope verbs(*FindVerbRegistry(Entities), "test");
        VerbDefinition open;
        open.Name = "test.open";
        open.Arguments.Children = { target, amount };
        open.Refusals = VerbRefusalsOf<TestOpenRefusal>();
        open.Result = MakeDataField(DataFieldKind::Entity, "opened", "Opened");
        (void)verbs.Declare(std::move(open));
        VerbDefinition keep;
        keep.Name = "test.keep";
        keep.Kind = VerbKind::Lease;
        keep.Arguments.Children = { target };
        (void)verbs.Declare(std::move(keep));

        AuthoredQueryRegistrationScope queries(*FindAuthoredQueryRegistry(Entities), "test");
        AuthoredQueryDefinition ready;
        ready.Name = "test.ready";
        ready.Result = MakeDataField(DataFieldKind::Bool, "result", "Ready");
        (void)queries.Declare(std::move(ready));
        EXPECT_TRUE(CommitTogether(verbs, queries));
    }
};

// What the steps of one running table read and write, with no graph run around them.
class LogicStepValues final : public LogicStepMemory
{
public:
    std::vector<AuthoredValue> Values;

    AuthoredReading Find(std::uint16_t input, AuthoredValue&) const override
    {
        return Values[input].IsNone() ? AuthoredReading::Nothing() : AuthoredReading{ .Value = &Values[input] };
    }

    AuthoredValue* Writable(std::uint16_t input) override { return &Values[input]; }
};
