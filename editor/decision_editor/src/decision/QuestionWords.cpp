#include "decision/QuestionWords.h"

#include "data/DataDocument.h"
#include "json/JsonObjectEdit.h"
#include "vocabulary/AuthoredConstantText.h"
#include "vocabulary/AuthoredWords.h"

#include <authored/AuthoredQueryCall.h>
#include <authored/AuthoredValueText.h>
#include <logic/decision/DecisionRule.h>

#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <variant>

namespace
{
// Those of kDecisionEntities, in its order.
constexpr std::array<std::string_view, 2> kEntityWords{ "it", "its target" };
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

JsonValue SaidEntity(std::string_view entity)
{
    const auto known = std::ranges::find(kDecisionEntities, entity);
    return SaidAs(known != kDecisionEntities.end()
                      ? kEntityWords[static_cast<std::size_t>(known - kDecisionEntities.begin())]
                      : entity);
}

// What `rule` asks its question with, whoever it is about among them.
JsonValue ArgumentsSaid(const AuthoringNames& names, const JsonValue& rule)
{
    const JsonValue* written = FindMember(rule, "arguments");
    JsonValue said = written != nullptr && written->IsObject() ? *written : JsonValue(JsonValue::Object{});
    if (const JsonValue* entities = FindMember(rule, "entities"); entities != nullptr && entities->IsObject())
        for (const auto& [argument, entity] : entities->AsObject())
            SetMember(said, argument, SaidEntity(entity.IsString() ? std::string_view(entity.AsString()) : std::string_view()));
    const AuthoredQueryDefinition* query = names.Query(ReadMemberString(rule, "query"));
    const std::optional<std::string_view> asker = query != nullptr ? AskerArgumentOf(*query) : std::nullopt;
    if (asker && FindMember(said, *asker) == nullptr)
        SetMember(said, *asker, SaidAs(kEntityWords.front()));
    return said;
}

// A rule as the conditions of other authored logic are written, which say a yes or no beside the bounds.
JsonValue AsCondition(const AuthoringNames& names, const JsonValue& rule)
{
    JsonValue condition = rule;
    SetMember(condition, "arguments", ArgumentsSaid(names, rule));
    const JsonValue* require = FindMember(rule, "require");
    if (const JsonValue* expect = require != nullptr ? FindMember(*require, "expect") : nullptr)
    {
        SetMember(condition, "expect", *expect);
        EraseMember(condition, "require");
    }
    return condition;
}
// A phrase says whose something is with "'s", and "it" has a word of its own for that.
std::string WithIts(std::string words)
{
    constexpr std::string_view kItIs = "it's ";
    for (std::size_t at = words.find(kItIs); at != std::string::npos; at = words.find(kItIs, at + 1))
        if (at == 0 || words[at - 1] == ' ' || words[at - 1] == '(')
            words.replace(at, kItIs.size(), "its ");
    return words;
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
    return WithIts(WordsForQuery(AuthoredWording{ .Names = names }, question.Query, &given));
}

std::string WordsForRules(const AuthoringNames& names, const JsonValue* rules)
{
    JsonValue::Array conditions;
    for (const JsonValue& rule : JsonElementsOf(rules))
        conditions.push_back(AsCondition(names, rule));
    const JsonValue all(std::move(conditions));
    return WithIts(WordsForConditions(AuthoredWording{ .Names = names }, &all));
}
