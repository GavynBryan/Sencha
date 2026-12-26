#include <logic/selection/SelectionTableDesc.h>

#include <authored/AuthoredQueryRegistry.h>
#include <core/json/JsonEquals.h>

#include <algorithm>
#include <format>
#include <optional>
#include <utility>

namespace
{
    [[nodiscard]] std::optional<std::uint8_t> IndexOf(std::span<const std::string> names, std::string_view name)
    {
        const auto found = std::ranges::find(names, name);
        if (found == names.end())
            return std::nullopt;
        return static_cast<std::uint8_t>(found - names.begin());
    }

    bool CompileQuestion(const JsonValue& step, std::span<const std::string> known, SelectionConsiderationDesc& out,
                         std::string_view subject, std::vector<std::string>& errors)
    {
        out.Query = step.Find("query")->AsString();
        const JsonValue* constants = step.Find("arguments");
        out.Constants = constants != nullptr ? *constants : JsonValue(JsonValue::Object{});
        bool ok = true;
        if (const JsonValue* entities = step.Find("entities"))
        {
            for (const auto& [argument, entity] : entities->AsObject())
            {
                const std::string named = entity.IsString() ? entity.AsString() : std::string{};
                const std::optional<std::uint8_t> index = IndexOf(known, named);
                if (!index)
                {
                    errors.push_back(std::format("{}: '{}' is not an entity it can ask about", subject, named));
                    ok = false;
                    continue;
                }
                if (out.Constants.Find(argument) != nullptr)
                {
                    errors.push_back(std::format("{}: argument '{}' is both a constant and an entity", subject,
                                                 argument));
                    ok = false;
                    continue;
                }
                out.EntityArguments.push_back({ argument, *index });
            }
        }
        return ok;
    }

    // Members named by the query's own arguments, which are checked when it binds.
    [[nodiscard]] DataFieldSchema OpenRecord(std::string key, std::string displayName)
    {
        DataFieldSchema field = MakeOptionalDataField(DataFieldKind::Record, std::move(key), std::move(displayName));
        field.OpenMembers = true;
        return field;
    }
}

bool SelectionConsiderationDesc::operator==(const SelectionConsiderationDesc& other) const
{
    return Query == other.Query && EntityArguments == other.EntityArguments && Rule == other.Rule
        && JsonEquals(Constants, other.Constants);
}

bool CompileSelectionConsideration(const JsonValue& step, std::span<const std::string> entities,
                                   SelectionConsiderationDesc& out, std::string_view subject,
                                   std::vector<std::string>& errors)
{
    return CompileQuestion(step, entities, out, subject, errors)
        && CompileConsiderationRule(step, out.Rule, subject, errors);
}

DataFieldSchema MakeSelectionConsiderationField()
{
    DataFieldSchema consideration = MakeDataField(DataFieldKind::Record, "consideration", "Consideration");
    DataFieldSchema query = MakeDataField(DataFieldKind::String, "query", "Query",
                                          "What is asked: an authored query that answers a number or a yes or no.");
    query.Reference.NamedIn = kMeasurableQueryNames;
    consideration.Children.push_back(std::move(query));
    consideration.Children.push_back(OpenRecord("entities", "Entity arguments"));
    consideration.Children.push_back(OpenRecord("arguments", "Constant arguments"));
    for (DataFieldSchema& field : MakeConsiderationRuleFields("Score an unmeasured value instead of disqualifying the option."))
        consideration.Children.push_back(std::move(field));
    return consideration;
}
