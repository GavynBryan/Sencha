#include "vocabulary/AuthoredComparisonRows.h"

#include "data/JsonObjectEdit.h"
#include "properties/SettingProperties.h"
#include "vocabulary/AuthoredSubjectRows.h"
#include "vocabulary/AuthoredValueRows.h"

#include <authored/AuthoredComparison.h>
#include <core/metadata/DataSchema.h>

#include <algorithm>
#include <array>
#include <format>
#include <span>
#include <utility>
#include <vector>

namespace
{
constexpr std::array<std::string_view, kAuthoredCompareNames.size()> kCompareLabels{
    "At least", "At most", "Above", "Below", "Equal to", "Not equal to",
};

bool CanCompare(const DataFieldSchema& field, AuthoredCompare compare)
{
    return AuthoredComparisonRefusal(field, compare, AuthoredComparandOf(field)).empty();
}

// Everything a condition can compare.
std::vector<ReadableValue> ComparablesOf(const AuthoringNames& names)
{
    std::vector<ReadableValue> found = EveryReadable(names.Sources);
    std::erase_if(found,
                  [](const ReadableValue& readable) { return !CanCompare(readable.Field, AuthoredCompare::Equals); });
    return found;
}

const JsonValue& ComparedIn(const JsonValue& condition)
{
    static const JsonValue kNone;
    const JsonValue* value = FindMember(condition, "value");
    return value != nullptr ? *value : kNone;
}

const ReadableValue* ComparedAmong(std::span<const ReadableValue> comparables, const JsonValue& condition)
{
    return FindReadable(comparables, ComparedIn(condition));
}

std::string_view LabelOf(const AuthoredCompareName& compare)
{
    return kCompareLabels[static_cast<std::size_t>(&compare - kAuthoredCompareNames.data())];
}

const AuthoredCompareName* CompareLabelled(std::string_view label)
{
    const auto found = std::ranges::find(kCompareLabels, label);
    return found != kCompareLabels.end() ? &kAuthoredCompareNames[static_cast<std::size_t>(found - kCompareLabels.begin())]
                                         : nullptr;
}

// The comparisons a value of `field`'s kind takes that `condition` does not make yet.
std::vector<std::string_view> UnusedCompares(const JsonValue& condition, const DataFieldSchema& field)
{
    std::vector<std::string_view> labels;
    for (const AuthoredCompareName& compare : kAuthoredCompareNames)
        if (CanCompare(field, compare.Value) && FindMember(condition, compare.Name) == nullptr)
            labels.push_back(LabelOf(compare));
    return labels;
}

std::size_t CompareCount(const JsonValue& condition)
{
    return static_cast<std::size_t>(std::ranges::count_if(kAuthoredCompareNames, [&](const AuthoredCompareName& compare) {
        return FindMember(condition, compare.Name) != nullptr;
    }));
}

// Adds the comparison written as `compare`, with what a new value of its kind starts at.
bool AddComparison(JsonValue& condition, std::string_view compare, const DataFieldSchema& field,
                   const AuthoringNames& names)
{
    std::optional<JsonValue> with = StartingAuthoredValue(AuthoredComparandOf(field), names);
    if (with)
        SetMember(condition, compare, std::move(*with));
    return with.has_value();
}

// The way a new one starts: a number at least, anything else equal.
bool StartComparing(JsonValue& condition, const DataFieldSchema& field, const AuthoringNames& names)
{
    for (const AuthoredCompareName& compare : kAuthoredCompareNames)
        EraseMember(condition, compare.Name);
    const std::string_view compare = CanCompare(field, AuthoredCompare::AtLeast) ? "at_least" : "equals";
    return AddComparison(condition, compare, field, names);
}

bool SameComparand(const DataFieldSchema& a, const DataFieldSchema& b)
{
    return AuthoredComparandOf(a).Kind == AuthoredComparandOf(b).Kind
        && std::ranges::equal(a.EnumChoices, b.EnumChoices, {}, &DataEnumChoice::Value, &DataEnumChoice::Value);
}

bool ChooseCompared(JsonValue& condition, const std::vector<ReadableValue>& comparables,
                    const AuthoringNames& names, std::string_view name)
{
    const auto chosen = std::ranges::find(comparables, name, &ReadableValue::Name);
    if (chosen == comparables.end())
        return false;
    const ReadableValue* old = ComparedAmong(comparables, condition);
    if ((old == nullptr || !SameComparand(old->Field, chosen->Field))
        && !StartComparing(condition, chosen->Field, names))
        return false;
    JsonValue value = StartingReading(*chosen, names);
    const bool sameKind = old != nullptr && old->Field.Kind == chosen->Field.Kind;
    SetMember(condition, "value", sameKind ? WithModifiersOf(ComparedIn(condition), std::move(value)) : std::move(value));
    return true;
}

// The comparison written as `from`, made `label` instead.
bool ChangeComparison(JsonValue& condition, const DataFieldSchema& field, std::string_view from, std::string_view label)
{
    if (const AuthoredCompareName* chosen = CompareLabelled(label); chosen != nullptr && chosen->Name == from)
        return true;
    const std::vector<std::string_view> unused = UnusedCompares(condition, field);
    if (std::ranges::find(unused, label) == unused.end())
        return false;
    const JsonValue with = *FindMember(condition, from);
    EraseMember(condition, from);
    SetMember(condition, CompareLabelled(label)->Name, with);
    return true;
}

// `part` is "<comparison>.<what of it>".
bool SetComparison(JsonValue& condition, const AuthoringNames& names, const DataFieldSchema& field,
                   std::string_view part, std::string_view value)
{
    const std::size_t dot = part.find('.');
    const std::string_view name = part.substr(0, dot);
    const JsonValue* with = FindMember(condition, name);
    if (dot == std::string_view::npos || with == nullptr
        || std::ranges::find(kAuthoredCompareNames, name, &AuthoredCompareName::Name) == kAuthoredCompareNames.end())
        return false;
    if (part.substr(dot + 1) == "compare")
        return ChangeComparison(condition, field, name, value);
    const std::optional<JsonValue> edited =
        EditedAuthoredValue({ .Field = AuthoredComparandOf(field), .Names = names, .Compared = true }, with,
                            part.substr(dot + 1), value);
    if (!edited || edited->IsNull())
        return false;
    SetMember(condition, name, *edited);
    return true;
}

PropertyNode ComparisonRow(const JsonValue& condition, const std::string& key, const AuthoredCompareName& compare,
                           const DataFieldSchema& field, const AuthoringNames& names)
{
    DataFieldSchema with = AuthoredComparandOf(field);
    with.DisplayName = LabelOf(compare);
    PropertyNode row = AuthoredValueRow(key, { .Field = with, .Names = names, .Compared = true },
                                        FindMember(condition, compare.Name));
    std::vector<std::string_view> offered = UnusedCompares(condition, field);
    offered.insert(offered.begin(), LabelOf(compare));
    row.Children.insert(row.Children.begin(),
                        OpenChoiceProperty(key + ".compare", "Is", std::move(offered), LabelOf(compare)));
    if (CompareCount(condition) > 1)
        row.Descriptor.Verbs.push_back({ .Id = "remove", .Label = "Remove", .Removes = true });
    return row;
}
} // namespace

void AppendComparedValueRows(const JsonValue& condition, const std::string& key,
                             const AuthoringNames& names, PropertyNode& row)
{
    const JsonValue& value = ComparedIn(condition);
    const std::vector<ReadableValue> comparables = ComparablesOf(names);
    row.Descriptor.Label = std::format("{} is", ReadableName(comparables, value));
    AppendSubjectRows(key + ".value", "Value", { .Reading = &value, .Offered = comparables, .Names = names }, row);
    const ReadableValue* compared = ComparedAmong(comparables, condition);
    if (compared == nullptr)
        return;
    for (const AuthoredCompareName& compare : kAuthoredCompareNames)
        if (FindMember(condition, compare.Name) != nullptr)
            row.Children.push_back(ComparisonRow(condition, std::format("{}.is.{}", key, compare.Name), compare,
                                                 compared->Field, names));
    PropertyVerb add{ .Id = "add", .Label = "Add Comparison" };
    for (const std::string_view label : UnusedCompares(condition, compared->Field))
        add.Choices.emplace_back(label);
    if (!add.Choices.empty())
        row.Descriptor.Verbs.push_back(std::move(add));
}

bool SetComparedValue(JsonValue& condition, const AuthoringNames& names, std::string_view part,
                      std::string_view value)
{
    constexpr std::string_view kSubjectPart = "value.";
    const std::vector<ReadableValue> comparables = ComparablesOf(names);
    if (part == "value")
        return ChooseCompared(condition, comparables, names, value);
    if (part.starts_with(kSubjectPart))
    {
        std::optional<JsonValue> asked =
            EditedSubject({ .Reading = &ComparedIn(condition), .Offered = comparables, .Names = names },
                          part.substr(kSubjectPart.size()), value);
        if (asked)
            SetMember(condition, "value", std::move(*asked));
        return asked.has_value();
    }
    const ReadableValue* compared = ComparedAmong(comparables, condition);
    return part.starts_with("is.") && compared != nullptr
        && SetComparison(condition, names, compared->Field, part.substr(3), value);
}

bool ActOnComparedValue(JsonValue& condition, const AuthoringNames& names, std::string_view part,
                        std::string_view verb, std::string_view choice)
{
    if (verb == "remove" && part.starts_with("is."))
    {
        const std::string_view name = part.substr(3);
        const bool made = FindMember(condition, name) != nullptr && CompareCount(condition) > 1;
        if (made)
            EraseMember(condition, name);
        return made;
    }
    const std::vector<ReadableValue> comparables = ComparablesOf(names);
    const ReadableValue* compared = ComparedAmong(comparables, condition);
    if (verb != "add" || !part.empty() || compared == nullptr)
        return false;
    const std::vector<std::string_view> unused = UnusedCompares(condition, compared->Field);
    return std::ranges::find(unused, choice) != unused.end()
        && AddComparison(condition, CompareLabelled(choice)->Name, compared->Field, names);
}

std::optional<JsonValue> StartedComparedValue(const AuthoringNames& names)
{
    const std::vector<ReadableValue> comparables = ComparablesOf(names);
    if (comparables.empty())
        return std::nullopt;
    // Rather what the occurrence carries than who took part, which every occurrence says.
    auto first = std::ranges::find_if(
        comparables, [](const ReadableValue& each) { return each.Field.Kind != DataFieldKind::Entity; });
    if (first == comparables.end())
        first = comparables.begin();
    JsonValue condition(JsonValue::Object{ { "value", StartingReading(*first, names) } });
    return StartComparing(condition, first->Field, names) ? std::optional(std::move(condition)) : std::nullopt;
}
