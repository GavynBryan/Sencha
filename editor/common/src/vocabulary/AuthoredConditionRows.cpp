#include "vocabulary/AuthoredConditionRows.h"

#include "data/DataArrayEdit.h"
#include "data/JsonObjectEdit.h"
#include "properties/PropertyMoveVerbs.h"
#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"
#include "vocabulary/AuthoredComparisonRows.h"
#include "vocabulary/AuthoredSubjectRows.h"
#include "vocabulary/AuthoredValueRows.h"

#include <core/json/JsonStringify.h>
#include <core/metadata/DataSchema.h>

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kEntityCondition = "Entity has\xE2\x80\xA6";
constexpr std::string_view kTagCondition = "Tag is\xE2\x80\xA6";
constexpr std::string_view kGoneCondition = "Entity is gone";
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
    const AuthoringNames& Names;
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

std::vector<std::string_view> ConditionQueries(const AuthoringNames& names)
{
    std::vector<std::string_view> asked;
    if (names.Queries == nullptr)
        return asked;
    for (const AuthoredQueryId id : names.Queries->Live())
    {
        const AuthoredQueryDefinition& query = *names.Queries->Get(id);
        if (UnwrapDataField(query.Result).Kind == DataFieldKind::Bool || AnswersANumber(query))
            asked.push_back(query.Name);
    }
    return asked;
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

std::optional<std::string_view> WithoutPrefix(std::string_view key, std::string_view prefix)
{
    return key.starts_with(prefix) ? std::optional(key.substr(prefix.size())) : std::nullopt;
}

// The conditions about one thing: the member that names it, what it must be, and what else is asked of it.
struct SubjectForm
{
    std::string_view Member;
    DataFieldKind Kind = DataFieldKind::Entity;
    std::string_view Label;
    std::string_view Asks;
    bool Has = false;
    bool Tags = false;
};
constexpr SubjectForm kEntityForm{ .Member = "entity", .Label = "Entity", .Asks = "has", .Has = true, .Tags = true };
constexpr SubjectForm kTagForm{ .Member = "tag", .Kind = DataFieldKind::GameplayTag, .Label = "Tag", .Asks = "is",
                                .Tags = true };
constexpr SubjectForm kGoneForm{ .Member = "gone", .Label = "Entity", .Asks = "is gone" };

JsonValue SubjectIn(const JsonValue& condition, const SubjectForm& form)
{
    const JsonValue* written = FindMember(condition, form.Member);
    return written != nullptr ? ReadingByName(*written) : JsonValue();
}

template <const SubjectForm& Form>
void SubjectFormRows(const ConditionView& view, PropertyNode& row)
{
    const std::vector<ReadableValue> offered = ReadableOfKind(view.Names.Sources, Form.Kind);
    const JsonValue subject = SubjectIn(view.Condition, Form);
    row.Descriptor.Label = std::format("{} {}", ReadableName(offered, subject), Form.Asks);
    AppendSubjectRows(std::format("{}.{}", view.Key, Form.Member), std::string(Form.Label),
                      { .Reading = &subject, .Offered = offered, .Names = view.Names }, row);
    if (Form.Has)
        row.Children.push_back(TextProperty(view.Key + ".has", "Components", ReadMemberNames(view.Condition, "has"),
                                            "Component identities, separated by commas."));
    if (Form.Tags)
        AppendTagRows(view, row);
}

template <const SubjectForm& Form>
bool SetSubjectForm(JsonValue& condition, const AuthoringNames& names, std::string_view part, std::string_view value)
{
    if (Form.Has && part == "has")
    {
        SetMember(condition, "has", NamesIn(value));
        return true;
    }
    if (const std::optional<std::string_view> clause = WithoutPrefix(part, "tags."))
        return Form.Tags && SetTags(condition, *clause, value);
    if (!part.starts_with(Form.Member))
        return false;
    const std::vector<ReadableValue> offered = ReadableOfKind(names.Sources, Form.Kind);
    const JsonValue subject = SubjectIn(condition, Form);
    const std::string_view rest = part.substr(Form.Member.size());
    const std::optional<JsonValue> edited = EditedSubject({ .Reading = &subject, .Offered = offered, .Names = names },
                                                          rest.starts_with('.') ? rest.substr(1) : rest, value);
    if (edited)
        SetMember(condition, Form.Member, PortByName(*edited));
    return edited.has_value();
}

std::optional<JsonValue> StartedSubject(const SubjectForm& form, const AuthoringNames& names)
{
    const std::vector<ReadableValue> offered = ReadableOfKind(names.Sources, form.Kind);
    const ReadableValue* starts = StartingEntity(offered, names);
    if (starts == nullptr)
        return std::nullopt;
    JsonValue condition(JsonValue::Object{
        { std::string(form.Member), PortByName(StartingReading(*starts, names)) } });
    if (form.Has)
        SetMember(condition, "has", JsonValue(JsonValue::Array{}));
    else if (form.Tags)
        SetMember(condition, "tags", JsonValue(JsonValue::Object{ { "any", JsonValue(JsonValue::Array{}) } }));
    return condition;
}

std::string BoundText(const JsonValue* require, std::string_view bound)
{
    const JsonValue* value = require != nullptr ? FindMember(*require, bound) : nullptr;
    return value != nullptr && value->IsNumber() ? NumberText(value->AsNumber()) : std::string();
}

void QueryRows(const ConditionView& view, PropertyNode& row)
{
    const std::string name = ReadMemberString(view.Condition, "query");
    const AuthoredQueryDefinition* query = view.Names.Query(name);
    row.Descriptor.Label = query != nullptr && !query->DisplayName.empty() ? query->DisplayName : name;
    row.Children.push_back(OpenChoiceProperty(view.Key + ".query", "Query", ConditionQueries(view.Names), name));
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
        AppendAuthoredFieldRows(view.Key + ".arguments", query->Arguments, FindMember(view.Condition, "arguments"),
                                view.Names, row);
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

bool SetQuery(JsonValue& condition, const AuthoringNames& names, std::string_view part,
              std::string_view value)
{
    if (part == "query")
    {
        const AuthoredQueryDefinition* query = names.Query(value);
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
    const std::optional<std::string_view> argument = WithoutPrefix(part, "arguments.");
    const AuthoredQueryDefinition* query = names.Query(ReadMemberString(condition, "query"));
    return argument && query != nullptr
        && SetAuthoredField(condition, "arguments", query->Arguments, *argument, value, names);
}

// The member that says what kind a condition is, its rows, and the edit of one of them.
struct ConditionForm
{
    std::string_view Member;
    void (*Rows)(const ConditionView&, PropertyNode&);
    bool (*Set)(JsonValue&, const AuthoringNames&, std::string_view part, std::string_view value);
};

void ValueRows(const ConditionView& view, PropertyNode& row)
{
    AppendComparedValueRows(view.Condition, view.Key, view.Names, row);
}

constexpr std::array<ConditionForm, 5> kForms{ {
    { kEntityForm.Member, SubjectFormRows<kEntityForm>, SetSubjectForm<kEntityForm> },
    { kTagForm.Member, SubjectFormRows<kTagForm>, SetSubjectForm<kTagForm> },
    { kGoneForm.Member, SubjectFormRows<kGoneForm>, SetSubjectForm<kGoneForm> },
    { "query", QueryRows, SetQuery },
    { "value", ValueRows, SetComparedValue },
} };

const ConditionForm* FormOf(const JsonValue& condition)
{
    const auto form = std::ranges::find_if(
        kForms, [&](const ConditionForm& each) { return FindMember(condition, each.Member) != nullptr; });
    return form != kForms.end() ? &*form : nullptr;
}

PropertyVerb AddConditionVerb(const AuthoringNames& names, std::size_t depth)
{
    PropertyVerb add{ .Id = "add", .Label = "Add Condition" };
    const auto offer = [&add](std::string_view choice, std::string_view note) {
        add.Choices.emplace_back(choice);
        add.ChoiceNotes.emplace_back(note);
    };
    offer(kEntityCondition, "An entity carries components and gameplay tags.");
    if (!ReadableOfKind(names.Sources, DataFieldKind::GameplayTag).empty())
        offer(kTagCondition, "A tag that can be read here, such as the attack that struck.");
    offer(kGoneCondition, "An entity has ended, or was never given.");
    offer(kValueCondition, "Anything that can be read here, compared with another value.");
    if (depth + 1 < kAuthoredConditionDepth)
        for (const ConditionGroup& group : kGroups)
            offer(group.Choice, group.Note);
    for (const std::string_view query : ConditionQueries(names))
        offer(query, {});
    return add;
}

PropertyNode ConditionRow(const ConditionView& view, std::size_t index, std::size_t count);

void AppendConditionRows(const JsonValue* conditions, const std::string& prefix,
                         const AuthoringNames& names, std::size_t depth, PropertyNode& into)
{
    if (conditions == nullptr || (!conditions->IsArray() && !conditions->IsObject()))
        return;
    const std::span<const JsonValue> listed =
        conditions->IsArray() ? std::span<const JsonValue>(conditions->AsArray()) : std::span(conditions, 1);
    for (std::size_t i = 0; i < listed.size(); ++i)
    {
        const std::string key = std::format("{}c{}", prefix, i);
        into.Children.push_back(ConditionRow({ listed[i], key, names, depth }, i, listed.size()));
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
        row.Descriptor.Verbs.push_back(AddConditionVerb(view.Names, view.Depth + 1));
    if (group.Member != kNegated)
        AppendConditionRows(&within, view.Key + ".", view.Names, view.Depth + 1, row);
    else if (!HoldsNothing(within))
    {
        const std::string key = view.Key + ".c0";
        row.Children.push_back(ConditionRow({ within, key, view.Names, view.Depth + 1 }, 0, 1));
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

std::optional<JsonValue> StartedCondition(std::string_view choice, const AuthoringNames& names)
{
    if (choice == kValueCondition)
        return StartedComparedValue(names);
    if (const auto group = std::ranges::find(kGroups, choice, &ConditionGroup::Choice); group != kGroups.end())
        return JsonValue(JsonValue::Object{ { std::string(group->Member),
                                              group->Member == kNegated ? JsonValue(JsonValue::Object{})
                                                                        : JsonValue(JsonValue::Array{}) } });
    for (const auto& [offered, form] : { std::pair{ kEntityCondition, &kEntityForm }, std::pair{ kTagCondition, &kTagForm },
                                         std::pair{ kGoneCondition, &kGoneForm } })
        if (choice == offered)
            return StartedSubject(*form, names);
    const AuthoredQueryDefinition* query = names.Query(choice);
    return query != nullptr
        ? std::optional(QueryConditionOf(*query, StartingAuthoredFields(query->Arguments, names)))
        : std::nullopt;
}

bool AddWithin(JsonValue& within, const AuthoringNames& names, std::size_t depth, std::string_view choice)
{
    std::optional<JsonValue> started = StartedCondition(choice, names);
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

PropertyNode AuthoredConditionListRow(const ConditionListPlace& place, const JsonValue* conditions,
                                      const AuthoringNames& names)
{
    PropertyNode list = GroupProperty(place.Key, place.Label);
    list.Descriptor.Tooltip = place.Tooltip;
    list.Descriptor.Verbs.push_back(AddConditionVerb(names, 0));
    AppendConditionRows(conditions, place.Within, names, 0, list);
    return list;
}

JsonValue& ConditionListIn(JsonValue& owner, std::string_view member)
{
    const JsonValue* held = FindMember(owner, member);
    if (held == nullptr || !held->IsArray())
        SetMember(owner, member, JsonValue(held != nullptr && held->IsObject() ? JsonValue::Array{ *held }
                                                                               : JsonValue::Array{}));
    return *FindMember(owner, member);
}

bool SetAuthoredCondition(JsonValue& conditions, const AuthoringNames& names, std::string_view key,
                       std::string_view value)
{
    const std::optional<ConditionPlace> place = ConditionAt(conditions, key);
    const ConditionForm* form = place ? FormOf(*place->Condition) : nullptr;
    return form != nullptr && form->Set(*place->Condition, names, place->Rest, value);
}

bool ActOnAuthoredConditions(JsonValue& conditions, const AuthoringNames& names, std::string_view key,
                     std::string_view verb, std::string_view choice)
{
    if (key.empty())
        return verb == "add" && AddWithin(conditions, names, 0, choice);
    const std::optional<ConditionPlace> place = ConditionAt(conditions, key);
    if (!place)
        return false;
    if (FindMember(*place->Condition, "value") != nullptr && (verb == "add" || !place->Rest.empty()))
        return ActOnComparedValue(*place->Condition, names, place->Rest, verb, choice);
    if (!place->Rest.empty())
        return false;
    if (verb == "remove")
        return RemoveCondition(*place);
    if (const ConditionGroup* group = GroupOf(*place->Condition); group != nullptr && verb == "add")
        return AddWithin(*FindMember(*place->Condition, group->Member), names, place->Depth + 1, choice);
    const int places = MoveVerbPlaces(verb);
    return places != 0 && place->Within->IsArray()
        && MoveDataArrayElement(*place->Within, place->Index, places) == DataArrayEditResult::Applied;
}
