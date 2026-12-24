#include <logic/decision/DecisionTactic.h>

#include <authored/AuthoredDataRead.h>
#include <core/text/JoinText.h>

#include <algorithm>
#include <utility>

namespace
{
    DataSchema TacticSchema()
    {
        DataSchema schema = DataTypeSchema<DecisionTactic>();
        schema.NumbersNameParameters = true;
        return schema;
    }

    DataAssetCompileResult CompileTacticAsset(const JsonValue& data)
    {
        DataAssetCompileResult result;
        auto desc = std::make_shared<DecisionTacticDesc>();
        std::vector<std::string> errors;
        if (!CompileDecisionTactic(data, {}, desc->Tactic, errors, &result.Dependencies))
        {
            result.Error = JoinText(errors, "; ");
            result.Dependencies.clear();
            return result;
        }
        desc->Authored = std::make_shared<const JsonValue>(data);
        result.Value = std::move(desc);
        return result;
    }
}

std::string DecisionTactic::Finish(DecisionTactic& tactic)
{
    for (const DecisionRule& need : tactic.Needs)
        if (need.Consideration.Rule.Mode != ConsiderationMode::Require)
            return "need '" + need.Consideration.Query
                + "' is a score; a tactic says what must be true ('require'), and who uses it what it prefers";
    return {};
}

bool CompileDecisionTactic(const JsonValue& data, std::span<const AuthoredParameterValue> given, DecisionTactic& out,
                           std::vector<std::string>& errors, std::vector<AssetRef>* dependencies)
{
    std::vector<AuthoredParameter> declared;
    AuthoredParameterFill filled;
    if (!CheckAndFillAuthoredParameters(data, TacticSchema(), given, declared, filled, errors))
        return false;
    out = DecisionTactic{};
    AuthoredDataReading reading;
    reading.Path = std::string(kDataTypeAssetPath);
    if (!ReadAuthoredData(filled.Document, out, reading))
    {
        errors.push_back(std::move(reading.Error));
        return false;
    }
    if (dependencies != nullptr)
        *dependencies = std::move(reading.Dependencies);
    return true;
}

void RegisterDecisionTacticData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas)
{
    using Definition = DataTypeDefinition<DecisionTactic>;
    if (!types.Register({ std::string(Definition::TypeName), Definition::Version, &CompileTacticAsset }))
        return;
    if (!schemas.Register(TacticSchema()))
        (void)types.Unregister(Definition::TypeName);
}
