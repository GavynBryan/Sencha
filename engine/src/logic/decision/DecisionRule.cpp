#include <logic/decision/DecisionRule.h>

#include <format>
#include <utility>
#include <vector>

void AuthoredValueTraits<DecisionRule>::Describe(DataFieldSchema& field)
{
    DataFieldSchema consideration = MakeSelectionConsiderationField();
    field.Kind = consideration.Kind;
    field.Children = std::move(consideration.Children);
}

bool AuthoredValueTraits<DecisionRule>::ReadData(const JsonValue& value, DecisionRule& out, AuthoredDataReading& reading)
{
    std::vector<std::string> errors;
    const std::string subject = std::format("'{}'", value.Find("query")->AsString());
    return CompileSelectionConsideration(value, kDecisionEntities, out.Consideration, subject, errors)
        || reading.Fail(errors.front());
}
