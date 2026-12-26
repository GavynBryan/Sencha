#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredParameters.h>
#include <assets/data/DataType.h>
#include <core/assets/AssetRef.h>
#include <core/json/JsonValue.h>
#include <logic/decision/DecisionAction.h>
#include <logic/decision/DecisionRule.h>

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class DataAssetTypeRegistry;
class DataSchemaRegistry;

// One manoeuvre, written once and used by any agent: what it does and what must be true to
// do it. Which agents want it, and when, is theirs to say (DecisionTacticUse).
// Docs: docs/gameplay/decision-agent.md, "Tactics".
struct SENCHA_DATA_TYPE("decision.tactic", 1)
       SENCHA_LABEL("Tactic")
       SENCHA_DESCRIPTION("One manoeuvre: the ability it runs, where that goes, and what must be true to do it.")
DecisionTactic
{
    SENCHA_FIELD("label") SENCHA_LABEL("Label") SENCHA_TOOLTIP("What the editor calls it.") SENCHA_OPTIONAL
    std::string Label{};

    SENCHA_FIELD("parameters") SENCHA_LABEL("Parameters") SENCHA_TOOLTIP("The numbers an agent may change.")
    SENCHA_WIDGET("cards") SENCHA_TITLED_BY("key") SENCHA_OPTIONAL
    std::vector<AuthoredParameter> Parameters{};

    SENCHA_INLINE
    DecisionAction Action{};

    SENCHA_FIELD("needs") SENCHA_LABEL("Needs") SENCHA_TOOLTIP("What must be true for it to be chosen at all.")
    SENCHA_WIDGET("cards") SENCHA_TITLED_BY("query") SENCHA_OPTIONAL
    std::vector<DecisionRule> Needs{};

    // Refuses a need that scores: how much an agent wants a tactic is the agent's to say.
    static std::string Finish(DecisionTactic& tactic);
};

// The compiled asset: every agent that gives it other values compiles it again from this.
struct DecisionTacticDesc
{
    // With each parameter at its default.
    DecisionTactic Tactic;
    std::shared_ptr<const JsonValue> Authored;
};

// Collects every problem before returning false. A parameter not in `given` takes its default.
[[nodiscard]] bool CompileDecisionTactic(const JsonValue& data, std::span<const AuthoredParameterValue> given,
                                         DecisionTactic& out, std::vector<std::string>& errors,
                                         std::vector<AssetRef>* dependencies = nullptr);

void RegisterDecisionTacticData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas);

#if !defined(SENCHA_CODEGEN)
#  include <logic/decision/DecisionTactic.sencha.h>
#endif
