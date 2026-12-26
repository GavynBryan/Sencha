#pragma once

#include "vocabulary/AuthoringNames.h"

#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>

#include <span>
#include <string>
#include <string_view>

// What authored logic says, as a person would: the values, conditions and calls of a graph, a response or an
// ability. Read from what is written, so whatever is unfinished still reads. docs/gameplay/authored-api.md, "Phrases".

struct AuthoredWording;

// A condition only some logic has, by the member that says so.
struct AuthoredConditionWords
{
    std::string_view Member;
    // `body` is what the condition has under that member.
    std::string (*Say)(const AuthoredWording& wording, const JsonValue& condition, const JsonValue& body) = nullptr;
};

struct AuthoredWording
{
    const AuthoringNames& Names;
    // The definition these are written in, which calls its slots, settings and locals by names of their own.
    const JsonValue* Definition = nullptr;
    std::span<const AuthoredConditionWords> Conditions{};
};

// `field` is what the value is for, where that is known: its choices and its units.
[[nodiscard]] std::string WordsForValue(const AuthoredWording& wording, const JsonValue& value,
                                        const DataFieldSchema& field = {});
// What `key` of one of the definition's lists is called there: "slots", "states", "locals".
[[nodiscard]] std::string WordsForNamed(const AuthoredWording& wording, std::string_view list, std::string_view key);

// "crate has sencha.rigid_body and has any of A, B": what `asked` says `entity` has, under "has" and "tags".
[[nodiscard]] std::string WordsForEntityHaving(const AuthoredWording& wording, const JsonValue& entity,
                                               const JsonValue& asked);
[[nodiscard]] std::string WordsForTagsHad(const JsonValue& query);
// "≥ 6", from the comparisons `condition` makes.
[[nodiscard]] std::string WordsForComparisons(const AuthoredWording& wording, const JsonValue& condition);
[[nodiscard]] std::string WordsForCondition(const AuthoredWording& wording, const JsonValue& condition);
// None, or a list of none.
[[nodiscard]] bool IsUnconditional(const JsonValue* conditions);
// Those of a list, joined by `between`; one written alone is a list of it.
[[nodiscard]] std::string WordsForConditions(const AuthoredWording& wording, const JsonValue* conditions,
                                             std::string_view between = " and ");

// What it does or asks when given `arguments`, by its phrase, or its name for one that has none.
[[nodiscard]] std::string WordsForVerb(const AuthoredWording& wording, std::string_view verb,
                                       const JsonValue* arguments);
[[nodiscard]] std::string WordsForQuery(const AuthoredWording& wording, std::string_view query,
                                        const JsonValue* arguments);
// `at` is where it happens, as words, and `carrying` what of its payload is said.
[[nodiscard]] std::string WordsForEvent(const AuthoredWording& wording, std::string_view event, std::string at,
                                        const JsonValue* carrying);
