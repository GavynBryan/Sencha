#pragma once

#include "DataSheetFixture.h"
#include "vocabulary/ProjectVocabulary.h"

#include <authored/AuthoredDataRead.h>
#include <logic/decision/DecisionProfile.h>

#include <format>
#include <memory>
#include <string>
#include <string_view>

// A project whose agents decide with a type of data of its own, "test.agent", and one of them: "brute".
struct DecisionProfileFixture : DataSheetFixture
{
    ProjectVocabulary Vocabulary{ Assets, {} };
    int Agents = 0;

    void SetUp() override
    {
        DataSchema agents;
        agents.TypeName = "test.agent";
        AuthoredValueTraits<DecisionProfile>::Describe(agents.Root);
        // A game's own type says more than what its agents decide with.
        DataFieldSchema& health = agents.Root.Children.emplace_back();
        health.Key = "health";
        health.Kind = DataFieldKind::Float;
        health.Required = false;
        health.Default = 100.0;
        ASSERT_TRUE(Assets.DataSchemas.Register(std::move(agents)));
        ASSERT_TRUE(Assets.DataTypes.Register(
            { .Name = "test.agent", .Compile = [](const JsonValue&) { return DataAssetCompileResult{ std::make_shared<int>(0), {}, {} }; } }));
        Write("act.sdata", R"({ "type": "ability.definition", "version": 1, "data": {
            "phases": [ { "key": "p_act", "then": [ { "key": "t_end", "to": "end" } ] } ] } })");
        Write("wait.sdata", Tactic());
        Write("throw.sdata", Tactic(R"(, "tags": [ "movement.grounded" ],
            "needs": [ { "query": "decision.sees_target", "require": { "expect": true } },
                       { "query": "decision.seconds_since_tactic", "arguments": { "tag": { "tag": "movement.grounded" } },
                         "require": { "min": 4 } } ])"));
        Write("leap.sdata", Tactic(R"(, "commits": true)"));
        Write("flank.sdata", Tactic(R"(, "position": "asset://data/beside.sdata",
            "claim": { "tag": "movement.grounded" })"));
        Write("beside.sdata", R"({ "type": "candidates.evaluation", "version": 1, "data": { "generators": [
            { "generator": "candidates.generator.points", "arguments": { "slot": "querier" } } ] } })");
        // "calm" waits; near its target, "angry" throws, leaps or flanks.
        Write("brute.sdata", R"({ "type": "test.agent", "version": 1, "data": { "name": "brute", "hostile": "movement.grounded",
            "states": [
                { "name": "calm", "tactics": [ { "name": "wait", "tactic": "asset://data/wait.sdata" } ],
                  "exits": [ { "to": "angry", "when": [ { "query": "decision.target_distance", "require": { "max": 10 } } ] } ] },
                { "name": "angry", "stay_at_least": 3, "tactics": [
                    { "name": "throw", "tactic": "asset://data/throw.sdata" },
                    { "name": "flank", "tactic": "asset://data/flank.sdata", "prefers": [ { "query": "decision.target_distance",
                      "score": { "weight": 1, "curve": { "shape": "linear", "low": 0, "high": 20 } } } ] },
                    { "name": "leap", "tactic": "asset://data/leap.sdata", "prefers": [ { "query": "decision.option_seconds",
                      "score": { "weight": 1, "curve": { "shape": "linear", "low": 0, "high": 100 } } } ] } ],
                  "exits": [ { "to": "calm", "when": [ { "query": "decision.target_distance", "require": { "min": 30 } } ] } ] } ] } })");
        Write("ghost.sdata", Tactic(R"(, "claim": { "tag": "nobody.declares_this" })"));
        OpenContent({ "test.agent", "decision.tactic", "candidates.evaluation" });
    }

    // The name of an agent with `members`, its tactics or states, at the top of its file.
    std::string WriteAgent(std::string_view members)
    {
        std::string name = std::format("agent_{}", Agents++);
        Write(name + ".sdata", std::format(R"({{ "type": "test.agent", "version": 1, "data": {{ "name": "one", "hostile": "movement.grounded", {} }} }})",
                                           members));
        Scan();
        return name;
    }

    static std::string Tactic(std::string_view more = "")
    {
        return std::format(R"({{ "type": "decision.tactic", "version": 1, "data": {{ "ability": "asset://data/act.sdata"{} }} }})",
                           more);
    }
};
