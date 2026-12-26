#include "logic/LogicMemberForms.h"

#include "properties/PropertyTree.h"
#include "vocabulary/AuthoredConditionRows.h"
#include "vocabulary/AuthoredValueRows.h"

#include <core/text/ValueText.h>

#include <array>
#include <format>

// Members that are a value, or conditions on values.

namespace
{
DataFieldSchema LabelledAs(const LogicMemberView& view, DataFieldSchema field)
{
    field.DisplayName = view.Label();
    field.Summary = view.Summary();
    field.Required = view.Stays();
    return field;
}

using FieldOf = DataFieldSchema (*)(const LogicMemberView&);

DataFieldSchema EntityOf(const LogicMemberView& view)
{
    return LabelledAs(view, MakeDataField(DataFieldKind::Entity, std::string(view.Member.Name), {}));
}

// Of whichever kind the variable it is for keeps; text until that is known.
DataFieldSchema VariablesField(const LogicMemberView& view)
{
    const ReadableValue* variable = LogicVariableNamed(view.Owner, view.Members);
    return LabelledAs(view, variable != nullptr ? variable->Field : MakeDataField(DataFieldKind::String, "to", {}));
}

template <FieldOf Field>
void ValueRows(const LogicMemberView& view, PropertyNode& into)
{
    const DataFieldSchema field = Field(view);
    into.Children.push_back(AuthoredValueRow(view.Key, { .Field = field, .Names = view.Members.Names }, view.Written()));
}

template <FieldOf Field>
bool SetValue(const LogicMemberEdit& edit, std::string_view value)
{
    const DataFieldSchema field = Field(edit.View());
    return edit.Write(EditedAuthoredValue({ .Field = field, .Names = edit.Members.Names },
                                          FindMember(edit.Owner, edit.Member.Name), edit.Part, value));
}

template <FieldOf Field>
JsonValue FirstValue(const LogicMemberView& view)
{
    return StartingAuthoredValue(Field(view), view.Members.Names).value_or(JsonValue(JsonValue::Object{}));
}

constexpr std::string_view kBetween = "between";
constexpr std::string_view kDrawn = "drawn";
constexpr std::array<std::string_view, 2> kBoundLabels = { "At least", "At most" };

DataFieldSchema SecondsField(std::string_view label)
{
    DataFieldSchema seconds = MakeDataField(DataFieldKind::Float, "seconds", std::string(label));
    seconds.Required = true;
    return seconds;
}

const JsonValue::Array* BoundsOf(const JsonValue* time)
{
    const JsonValue* between = time != nullptr ? FindMember(*time, kBetween) : nullptr;
    return between != nullptr && between->IsArray() && between->AsArray().size() == kBoundLabels.size()
        ? &between->AsArray()
        : nullptr;
}

JsonValue TimeBetween(JsonValue least, JsonValue most)
{
    return JsonValue(JsonValue::Object{
        { std::string(kBetween), JsonValue(JsonValue::Array{ std::move(least), std::move(most) }) } });
}

void SecondsRows(const LogicMemberView& view, PropertyNode& into)
{
    const JsonValue::Array* bounds = BoundsOf(view.Written());
    PropertyNode group;
    if (bounds == nullptr)
        group = AuthoredValueRow(view.Key, { .Field = SecondsField("Seconds"), .Names = view.Members.Names },
                                 view.Written());
    else
    {
        group = GroupProperty(view.Key, "Seconds");
        for (std::size_t i = 0; i < kBoundLabels.size(); ++i)
            group.Children.push_back(AuthoredValueRow(std::format("{}.{}.{}", view.Key, kBetween, i),
                                                      { .Field = SecondsField(kBoundLabels[i]),
                                                        .Names = view.Members.Names },
                                                      &(*bounds)[i]));
    }
    group.Children.insert(group.Children.begin(),
                          ToggleProperty(std::format("{}.{}", view.Key, kDrawn), "Drawn between two", bounds != nullptr,
                                         "A different time each time, somewhere from the first to the second."));
    into.Children.push_back(std::move(group));
}

std::optional<JsonValue> DrawnOrNot(const JsonValue* time, std::string_view value)
{
    const std::optional<bool> drawn = ParseToggle(value);
    if (!drawn || time == nullptr)
        return std::nullopt;
    const JsonValue::Array* bounds = BoundsOf(time);
    if (*drawn == (bounds != nullptr))
        return *time;
    return *drawn ? TimeBetween(*time, *time) : bounds->front();
}

std::optional<JsonValue> SecondsSet(const LogicMemberEdit& edit, std::string_view value)
{
    const JsonValue* time = FindMember(edit.Owner, edit.Member.Name);
    if (edit.Part == kDrawn)
        return DrawnOrNot(time, value);
    const JsonValue::Array* bounds = BoundsOf(time);
    const DataFieldSchema seconds = SecondsField("Seconds");
    const AuthoredValueUse use{ .Field = seconds, .Names = edit.Members.Names };
    if (bounds == nullptr)
        return EditedAuthoredValue(use, time, edit.Part, value);
    const std::optional<PropertyKeyIndex> bound = ParsePropertyKeyIndex(edit.Part, "between.");
    if (!bound || bound->Index >= bounds->size())
        return std::nullopt;
    JsonValue::Array edited = *bounds;
    std::optional<JsonValue> set = EditedAuthoredValue(use, &edited[bound->Index], bound->Rest, value);
    if (!set)
        return std::nullopt;
    edited[bound->Index] = std::move(*set);
    return TimeBetween(std::move(edited[0]), std::move(edited[1]));
}

bool SetSeconds(const LogicMemberEdit& edit, std::string_view value)
{
    return edit.Write(SecondsSet(edit, value));
}

JsonValue OneSecond(const LogicMemberView&)
{
    return JsonValue(JsonValue::Object{ { "const", JsonValue(1.0) } });
}

void ConditionsRows(const LogicMemberView& view, PropertyNode& into)
{
    into.Children.push_back(AuthoredConditionListRow({ .Key = view.Key,
                                                       .Within = view.Key + ".",
                                                       .Label = view.Label(),
                                                       .Tooltip = view.Summary() },
                                                     view.Written(), view.Members.Names));
}

// None left is the same as left out, where it may be.
bool KeepConditions(const LogicMemberEdit& edit)
{
    if (!edit.View().Stays() && FindMember(edit.Owner, edit.Member.Name)->AsArray().empty())
        EraseMember(edit.Owner, edit.Member.Name);
    return true;
}

bool SetCondition(const LogicMemberEdit& edit, std::string_view value)
{
    JsonValue* conditions = FindMember(edit.Owner, edit.Member.Name);
    return conditions != nullptr && SetAuthoredCondition(*conditions, edit.Members.Names, edit.Part, value);
}

bool ActOnConditions(const LogicMemberEdit& edit, std::string_view verb, std::string_view choice)
{
    return ActOnAuthoredConditions(ConditionListIn(edit.Owner, edit.Member.Name), edit.Members.Names, edit.Part, verb,
                                   choice)
        && KeepConditions(edit);
}

JsonValue NoConditions(const LogicMemberView&)
{
    return JsonValue(JsonValue::Array{});
}
} // namespace

const LogicMemberRowForm kValueRows{ .Form = LogicMemberForm::Value, .Rows = ValueRows<VariablesField>,
                                     .Set = SetValue<VariablesField>, .Starts = FirstValue<VariablesField> };
const LogicMemberRowForm kEntityRows{ .Form = LogicMemberForm::Entity, .Rows = ValueRows<EntityOf>,
                                      .Set = SetValue<EntityOf>, .Starts = FirstValue<EntityOf> };
const LogicMemberRowForm kSecondsRows{ .Form = LogicMemberForm::Seconds, .Rows = SecondsRows, .Set = SetSeconds,
                                       .Starts = OneSecond };
const LogicMemberRowForm kConditionsRows{ .Form = LogicMemberForm::Conditions, .Rows = ConditionsRows,
                                          .Set = SetCondition, .Act = ActOnConditions, .Starts = NoConditions };
