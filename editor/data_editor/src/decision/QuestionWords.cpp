#include "decision/QuestionWords.h"

#include "data/DataDocument.h"
#include "vocabulary/AuthoredConstantText.h"
#include "vocabulary/AuthoredWords.h"

#include <authored/AuthoredValueText.h>
#include <logic/decision/DecisionRule.h>

#include <algorithm>
#include <array>
#include <variant>

namespace
{
// Those of kDecisionEntities, in its order.
constexpr std::array<std::string_view, 2> kEntityWords{ "the agent", "its target" };
static_assert(kEntityWords.size() == std::tuple_size_v<std::remove_cvref_t<decltype(kDecisionEntities)>>);

JsonValue SaidAs(std::string_view words)
{
    JsonValue::Object said;
    said.emplace_back("port", std::string(words));
    return said;
}

// None for one left at its default, which goes without saying.
std::optional<JsonValue> SaidConstant(const DataFieldSchema& field, const AuthoredValue& value,
                                      const GameplayTagRegistry* tags)
{
    if (value.IsNone())
        return std::nullopt;
    const std::string text = AuthoredValueText(value, tags);
    const bool isDefault = !std::holds_alternative<std::monostate>(field.Default)
                        && AuthoredConstantText(CreateDefaultDataValue(field)) == text;
    return isDefault ? std::nullopt : AuthoredConstantFromText(field, text);
}
} // namespace

std::string WordsForQuestion(const AuthoringNames& names, const GameplayTagRegistry* tags, const SelectionQuestion& question)
{
    const AuthoredQueryDefinition* query = names.Query(question.Query);
    if (query == nullptr)
        return question.Query;
    JsonValue::Object arguments;
    for (std::size_t slot = 0; slot < query->Arguments.Children.size(); ++slot)
    {
        const DataFieldSchema& field = query->Arguments.Children[slot];
        const auto entity = std::ranges::find(question.EntitySlots, slot);
        if (entity != question.EntitySlots.end())
            arguments.emplace_back(field.Key,
                                   SaidAs(kEntityWords[question.Entities[static_cast<std::size_t>(entity - question.EntitySlots.begin())]]));
        else if (std::optional<JsonValue> said = SaidConstant(field, question.Call.Arguments.At(slot), tags))
            arguments.emplace_back(field.Key, std::move(*said));
    }
    const JsonValue given(std::move(arguments));
    return WordsForQuery(AuthoredWording{ .Names = names }, question.Query, &given);
}
