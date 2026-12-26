#include "vocabulary/SequenceConditionRows.h"

#include "data/DataArrayEdit.h"
#include "json/JsonObjectEdit.h"
#include "properties/PropertyMoveVerbs.h"
#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"
#include "vocabulary/SequenceArgumentRows.h"
#include "vocabulary/SequenceComparisonRows.h"

#include <core/json/JsonStringify.h>
#include <core/metadata/DataSchema.h>

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kEntityCondition = "Entity has\xE2\x80\xA6";
constexpr std::string_view kTagCondition = "Tag is\xE2\x80\xA6";
constexpr std::string_view kValueCondition = "Value is\xE2\x80\xA6";

// The conditions that hold others, by the member that says so.
struct ConditionGroup
{
    std::string_view Member;
    std::string_view Choice;
    std::string_view Note;
};
constexpr std::array<ConditionGroup, 3> kGroups{ {
    { "all", "All of\xE2\x80\xA6", "Holds when every condition in it does." },
    { "any", "Any of\xE2\x80\xA6", "Holds when at least one condition in it does." },
    { "not", "Not\xE2\x80\xA6", "Holds when the condition in it does not." },
} };

constexpr std::string_view kNegated = "not";

struct ConditionView
{
    const JsonValue& Condition;
    const std::string& Key;
    const VerbSequenceVocabulary& Vocabulary;
    std::size_t Depth = 0;
};

const ConditionGroup* GroupOf(const JsonValue& condition)
{
    const auto group = std::ranges::find_if(
        kGroups, [&](const ConditionGroup& each) { return FindMember(condition, each.Member) != nullptr; });
    return group != kGroups.end() ? &*group : nullptr;
}

bool AnswersANumber(const AuthoredQueryDefinition& query)
{
    return IsNumberKind(UnwrapDataField(query.Result).Kind);
}

std::vector<std::string_view> ConditionQueries(const VerbSequenceVocabulary& vocabulary)
{
    std::vector<std::string_view> names;
    if (vocabulary.Queries == nullptr)
        return names;
    for (const AuthoredQueryId id : vocabulary.Queries->Live())
    {
        const AuthoredQueryDefinition& query = *vocabulary.Queries->Get(id);
        if (UnwrapDataField(query.Result).Kind == DataFieldKind::Bool || AnswersANumber(query))
            names.push_back(query.Name);
    }
    return names;
}

JsonValue NamesIn(std::string_view text)
{
    JsonValue::Array names;
    std::size_t start = 0;
    while (start <= text.size())
    {
        const std::size_t comma = std::min(text.find(',', start), text.size());
        std::string_view name = text.substr(start, comma - start);
        while (!name.empty() && name.front() == ' ')
            name.remove_prefix(1);
        while (!name.empty() && name.back() == ' ')
            name.remove_suffix(1);
        if (!name.empty())
            names.emplace_back(std::string(name));
        start = comma + 1;
    }
    return JsonValue(std::move(names));
}

void AppendTagRows(const ConditionView& view, PropertyNode& row)
{
    const JsonValue* tags = FindMember(view.Condition, "tags");
    for (const std::string_view clause : { "all", "any", "none" })
        row.Children.push_back(TextProperty(std::format("{}.tags.{}", view.Key, clause), std::format("Tags: {}", clause),
                                            tags != nullptr ? ReadMemberNames(*tags, clause) : std::string(),
                                            "Gameplay tag names, separated by commas."));
}

bool SetTags(JsonValue& condition, std::string_view clause, std::string_view value)
{
    if (clause != "all" && clause != "any" && clause != "none")
        return false;
    if (FindMember(condition, "tags") == nullptr)
        SetMember(condition, "tags", JsonValue(JsonValue::Object{}));
    SetMember(*FindMember(condition, "tags"), clause, NamesIn(value));
    return true;
}

bool SetPort(JsonValue& condition, const VerbSequenceVocabulary& vocabulary, DataFieldKind kind,
             std::string_view member, std::string_view port)
{
    const std::vector<std::string_view> ports = SequencePortsOfKind(vocabulary.Ports, kind);
    if (std::ranges::find(ports, port) == ports.end())
        return false;
    SetMember(condition, member, JsonValue(std::string(port)));
    return true;
}

std::optional<std::string_view> WithoutPrefix(std::string_view key, std::string_view prefix)
{
    return key.starts_with(prefix) ? std::optional(key.substr(prefix.size())) : std::nullopt;
}

void EntityRows(const ConditionView& view, PropertyNode& row)
{
    const std::string port = ReadMemberString(view.Condition, "entity");
    row.Descriptor.Label = std::format("{} has", port);
    row.Children.push_back(SequenceChoice(view.Key + ".entity", "Entity",
                                          SequencePortsOfKind(view.Vocabulary.Ports, DataFieldKind::Entity), port));
    row.Children.push_back(TextProperty(view.Key + ".has", "Components", ReadMemberNames(view.Condition, "has"),
                                        "Component identities, separated by commas."));
    AppendTagRows(view, row);
}

bool SetEntity(JsonValue& condition, const VerbSequenceVocabulary& vocabulary, std::string_view part,
               std::string_view value)
{
    if (part == "entity")
        return SetPort(condition, vocabulary, DataFieldKind::Entity, "entity", value);
    if (part == "has")
    {
        SetMember(condition, "has", NamesIn(value));
        return true;
    }
    const std::optional<std::string_view> clause = WithoutPrefix(part, "tags.");
    return clause && SetTags(condition, *clause, value);
}

void TagRows(const ConditionView& view, PropertyNode& row)
{
    const std::string port = ReadMemberString(view.Condition, "tag");
    row.Descriptor.Label = std::format("{} is", port);
    row.Children.push_back(SequenceChoice(view.Key + ".tag", "Tag",
                                          SequencePortsOfKind(view.Vocabulary.Ports, DataFieldKind::GameplayTag), port,
                                          "Matches hierarchically: a tag counts as each of its parents."));
    AppendTagRows(view, row);
}

bool SetTag(JsonValue& condition, const VerbSequenceVocabulary& vocabulary, std::string_view part,
            std::string_view value)
{
    if (part == "tag")
        return SetPort(condition, vocabulary, DataFieldKind::GameplayTag, "tag", value);
    const std::optional<std::string_view> clause = WithoutPrefix(part, "tags.");
    return clause && SetTags(condition, *clause, value);
}

std::string BoundText(const JsonValue* require, std::string_view bound)
{
    const JsonValue* value = require != nullptr ? FindMember(*require, bound) : nullptr;
    return value != nullptr && value->IsNumber() ? NumberText(value->AsNumber()) : std::string();
}

void QueryRows(const ConditionView& view, PropertyNode& row)
{
    const std::string name = ReadMemberString(view.Condition, "query");
    const AuthoredQueryDefinition* query = view.Vocabulary.Query(name);
    row.Descriptor.Label = query != nullptr && !query->DisplayName.empty() ? query->DisplayName : name;
    row.Children.push_back(SequenceChoice(view.Key + ".query", "Query", ConditionQueries(view.Vocabulary), name));
    if (query != nullptr && AnswersANumber(*query))
    {
        const JsonValue* require = FindMember(view.Condition, "require");
        row.Children.push_back(TextProperty(view.Key + ".require.min", "At least", BoundText(require, "min"),
                                            "Holds when the answer is at least this; empty sets no floor."));
        row.Children.push_back(TextProperty(view.Key + ".require.max", "At most", BoundText(require, "max"),
                                            "Holds when the answer is at most this; empty sets no ceiling."));
    }
    else
    {
        const JsonValue* expect = FindMember(view.Condition, "expect");
        row.Children.push_back(ToggleProperty(view.Key + ".expect", "Holds when true",
                                              expect == nullptr || !expect->IsBool() || expect->AsBool()));
    }
    if (query != nullptr)
        AppendArgumentRows(view.Key, query->Arguments, FindMember(view.Condition, "arguments"),
                           { .Vocabulary = view.Vocabulary }, row);
}

JsonValue QueryConditionOf(const AuthoredQueryDefinition& query, JsonValue arguments)
{
    JsonValue condition(JsonValue::Object{ { "query", JsonValue(query.Name) }, { "arguments", std::move(arguments) } });
    if (AnswersANumber(query))
        SetMember(condition, "require", JsonValue(JsonValue::Object{ { "min", JsonValue(1.0) } }));
    return condition;
}

bool SetBound(JsonValue& condition, std::string_view bound, std::string_view value)
{
    if (bound != "min" && bound != "max")
        return false;
    if (FindMember(condition, "require") == nullptr)
        SetMember(condition, "require", JsonValue(JsonValue::Object{}));
    JsonValue& require = *FindMember(condition, "require");
    if (value.find_first_not_of(' ') == std::string_view::npos)
    {
        EraseMember(require, bound);
        return true;
    }
    const std::optional<double> number = ParseNumber(value);
    if (number)
        SetMember(require, bound, JsonValue(*number));
    return number.has_value();
}

bool SetQuery(JsonValue& condition, const VerbSequenceVocabulary& vocabulary, std::string_view part,
              std::string_view value)
{
    if (part == "query")
    {
        const AuthoredQueryDefinition* query = vocabulary.Query(value);
        if (query != nullptr)
            condition = QueryConditionOf(*query, JsonValue(JsonValue::Object{}));
        return query != nullptr;
    }
    if (part == "expect")
    {
        const std::optional<bool> on = ParseToggle(value);
        if (on)
            SetMember(condition, "expect", JsonValue(*on));
        return on.has_value();
    }
    if (const std::optional<std::string_view> bound = WithoutPrefix(part, "require."))
        return SetBound(condition, *bound, value);
    const std::optional<std::string_view> argument = WithoutPrefix(part, "arg.");
    const AuthoredQueryDefinition* query = vocabulary.Query(ReadMemberString(condition, "query"));
    return argument && query != nullptr
        && SetSequenceArgument(condition, query->Arguments, *argument, value, { .Vocabulary = vocabulary });
}

// The member that says what kind a condition is, its rows, and the edit of one of them.
struct ConditionForm
{
    std::string_view Member;
    void (*Rows)(const ConditionView&, PropertyNode&);
    bool (*Set)(JsonValue&, const VerbSequenceVocabulary&, std::string_view part, std::string_view value);
};

void ValueRows(const ConditionView& view, PropertyNode& row)
{
    AppendComparedValueRows(view.Condition, view.Key, view.Vocabulary, row);
}

constexpr std::array<ConditionForm, 4> kForms{ {
    { "entity", EntityRows, SetEntity },
    { "tag", TagRows, SetTag },
    { "query", QueryRows, SetQuery },
    { "value", ValueRows, SetComparedValue },
} };

const ConditionForm* FormOf(const JsonValue& condition)
{
    const auto form = std::ranges::find_if(
        kForms, [&](const ConditionForm& each) { return FindMember(condition, each.Member) != nullptr; });
    return form != kForms.end() ? &*form : nullptr;
}

PropertyVerb AddConditionVerb(const VerbSequenceVocabulary& vocabulary, std::size_t depth)
{
    PropertyVerb add{ .Id = "add", .Label = "Add Condition" };
    const auto offer = [&add](std::string_view choice, std::string_view note) {
        add.Choices.emplace_back(choice);
        add.ChoiceNotes.emplace_back(note);
    };
    offer(kEntityCondition, "An entity port carries components and gameplay tags.");
    if (!SequencePortsOfKind(vocabulary.Ports, DataFieldKind::GameplayTag).empty())
        offer(kTagCondition, "A tag the occurrence carries, such as the attack that made it.");
    offer(kValueCondition, "A port or a query's answer, compared with another value.");
    if (depth + 1 < kAuthoredConditionDepth)
        for (const ConditionGroup& group : kGroups)
            offer(group.Choice, group.Note);
    for (const std::string_view query : ConditionQueries(vocabulary))
        offer(query, {});
    return add;
}

PropertyNode ConditionRow(const ConditionView& view, std::size_t index, std::size_t count);

void AppendConditionRows(const JsonValue* conditions, const std::string& prefix,
                         const VerbSequenceVocabulary& vocabulary, std::size_t depth, PropertyNode& into)
{
    if (conditions == nullptr || !conditions->IsArray())
        return;
    const std::size_t count = conditions->AsArray().size();
    for (std::size_t i = 0; i < count; ++i)
    {
        const std::string key = std::format("{}c{}", prefix, i);
        into.Children.push_back(ConditionRow({ conditions->AsArray()[i], key, vocabulary, depth }, i, count));
    }
}

// Whether a "not" has no condition in it yet.
bool HoldsNothing(const JsonValue& negated)
{
    return !negated.IsObject() || negated.AsObject().empty();
}

void GroupRows(const ConditionView& view, const ConditionGroup& group, PropertyNode& row)
{
    row.Descriptor.Label = group.Choice.substr(0, group.Choice.find("\xE2\x80\xA6"));
    row.Descriptor.Tooltip = group.Note;
    const JsonValue& within = *FindMember(view.Condition, group.Member);
    if (group.Member != kNegated || HoldsNothing(within))
        row.Descriptor.Verbs.push_back(AddConditionVerb(view.Vocabulary, view.Depth + 1));
    if (group.Member != kNegated)
        AppendConditionRows(&within, view.Key + ".", view.Vocabulary, view.Depth + 1, row);
    else if (!HoldsNothing(within))
    {
        const std::string key = view.Key + ".c0";
        row.Children.push_back(ConditionRow({ within, key, view.Vocabulary, view.Depth + 1 }, 0, 1));
    }
}

PropertyNode ConditionRow(const ConditionView& view, std::size_t index, std::size_t count)
{
    PropertyNode row = GroupProperty(view.Key, "Condition");
    if (const ConditionForm* form = FormOf(view.Condition))
        form->Rows(view, row);
    else if (const ConditionGroup* group = GroupOf(view.Condition))
        GroupRows(view, *group, row);
    else
        row.Children.push_back(NoteProperty(view.Key + ".unknown", "Not a condition", JsonStringify(view.Condition)));
    AppendMoveVerbs(row.Descriptor.Verbs, index, count);
    row.Descriptor.Verbs.push_back({ .Id = "remove", .Label = "Remove", .Removes = true });
    return row;
}

// Where the condition a key names stands. `Within` is the list it is in, or a "not"'s own condition.
struct ConditionPlace
{
    JsonValue* Within = nullptr;
    JsonValue* Condition = nullptr;
    std::size_t Index = 0;
    std::size_t Depth = 0;
    // What of the condition the key goes on to name.
    std::string_view Rest;
};

std::optional<ConditionPlace> ConditionAt(JsonValue& conditions, std::string_view key)
{
    ConditionPlace place{ .Rest = key };
    while (const std::optional<PropertyKeyIndex> step = ParsePropertyKeyIndex(place.Rest, "c"))
    {
        place.Within = &conditions;
        if (place.Condition != nullptr)
        {
            const ConditionGroup* group = GroupOf(*place.Condition);
            if (group == nullptr)
                return std::nullopt;
            place.Within = FindMember(*place.Condition, group->Member);
            ++place.Depth;
        }
        const bool listed = place.Within->IsArray();
        if (step->Index >= (listed ? place.Within->AsArray().size() : 1u))
            return std::nullopt;
        place.Condition = listed ? &place.Within->AsArray()[step->Index] : place.Within;
        place.Index = step->Index;
        place.Rest = step->Rest;
    }
    return place.Condition != nullptr ? std::optional(place) : std::nullopt;
}

std::optional<JsonValue> StartedCondition(std::string_view choice, const VerbSequenceVocabulary& vocabulary)
{
    if (choice == kValueCondition)
        return StartedComparedValue(vocabulary);
    if (const auto group = std::ranges::find(kGroups, choice, &ConditionGroup::Choice); group != kGroups.end())
        return JsonValue(JsonValue::Object{ { std::string(group->Member),
                                              group->Member == kNegated ? JsonValue(JsonValue::Object{})
                                                                        : JsonValue(JsonValue::Array{}) } });
    if (choice == kEntityCondition || choice == kTagCondition)
    {
        const bool entity = choice == kEntityCondition;
        const std::vector<std::string_view> ports =
            SequencePortsOfKind(vocabulary.Ports, entity ? DataFieldKind::Entity : DataFieldKind::GameplayTag);
        if (ports.empty())
            return std::nullopt;
        JsonValue condition(JsonValue::Object{});
        SetMember(condition, entity ? "entity" : "tag",
                  JsonValue(std::string(StartingPortOf(ports, vocabulary.StartingPort))));
        SetMember(condition, entity ? "has" : "tags",
                  entity ? JsonValue(JsonValue::Array{})
                         : JsonValue(JsonValue::Object{ { "any", JsonValue(JsonValue::Array{}) } }));
        return condition;
    }
    const AuthoredQueryDefinition* query = vocabulary.Query(choice);
    return query != nullptr
        ? std::optional(QueryConditionOf(*query, StartingArguments(query->Arguments, vocabulary)))
        : std::nullopt;
}

bool AddWithin(JsonValue& within, const VerbSequenceVocabulary& vocabulary, std::size_t depth, std::string_view choice)
{
    std::optional<JsonValue> started = StartedCondition(choice, vocabulary);
    if (!started || (GroupOf(*started) != nullptr && depth + 1 >= kAuthoredConditionDepth))
        return false;
    if (within.IsArray())
        within.AsArray().push_back(std::move(*started));
    else if (HoldsNothing(within))
        within = std::move(*started);
    else
        return false;
    return true;
}

bool RemoveCondition(const ConditionPlace& place)
{
    if (place.Within->IsArray())
        return DeleteDataArrayElement(*place.Within, place.Index) == DataArrayEditResult::Applied;
    *place.Within = JsonValue(JsonValue::Object{});
    return true;
}
} // namespace

PropertyNode ConditionListRow(const JsonValue* conditions, const VerbSequenceVocabulary& vocabulary)
{
    PropertyNode when = GroupProperty("conditions", "Only when");
    when.Descriptor.Tooltip = "Every condition must hold for the commands to run.";
    when.Descriptor.Verbs.push_back(AddConditionVerb(vocabulary, 0));
    AppendConditionRows(conditions, {}, vocabulary, 0, when);
    return when;
}

bool SetConditionValue(JsonValue& conditions, const VerbSequenceVocabulary& vocabulary, std::string_view key,
                       std::string_view value)
{
    const std::optional<ConditionPlace> place = ConditionAt(conditions, key);
    const ConditionForm* form = place ? FormOf(*place->Condition) : nullptr;
    return form != nullptr && form->Set(*place->Condition, vocabulary, place->Rest, value);
}

bool ActOnConditions(JsonValue& conditions, const VerbSequenceVocabulary& vocabulary, std::string_view key,
                     std::string_view verb, std::string_view choice)
{
    if (key.empty())
        return verb == "add" && AddWithin(conditions, vocabulary, 0, choice);
    const std::optional<ConditionPlace> place = ConditionAt(conditions, key);
    if (!place)
        return false;
    if (FindMember(*place->Condition, "value") != nullptr && (verb == "add" || !place->Rest.empty()))
        return ActOnComparedValue(*place->Condition, vocabulary, place->Rest, verb, choice);
    if (!place->Rest.empty())
        return false;
    if (verb == "remove")
        return RemoveCondition(*place);
    if (const ConditionGroup* group = GroupOf(*place->Condition); group != nullptr && verb == "add")
        return AddWithin(*FindMember(*place->Condition, group->Member), vocabulary, place->Depth + 1, choice);
    const int places = MoveVerbPlaces(verb);
    return places != 0 && place->Within->IsArray()
        && MoveDataArrayElement(*place->Within, place->Index, places) == DataArrayEditResult::Applied;
}
