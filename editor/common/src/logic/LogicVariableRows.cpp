#include "logic/LogicVariableRows.h"

#include "data/JsonObjectEdit.h"
#include "properties/SettingProperties.h"
#include "vocabulary/AuthoredValueRows.h"

#include <assets/data/DataAssetTypeRegistry.h>
#include <core/assets/AssetRef.h>
#include <logic/graph/LogicVariableType.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kType = "type";
constexpr std::string_view kChoices = "choices";
constexpr std::string_view kOf = "of";
constexpr std::string_view kStarts = "starts";
constexpr std::string_view kStartsPart = "starts.";

DataFieldSchema StartField(DataFieldSchema field)
{
    field.DisplayName = "Starts as";
    field.Summary = "Left out, nothing is known of it until a step sets it.";
    field.Required = false;
    return field;
}

// What `of` can say for a variable of this kind; empty for a kind that has none.
std::vector<std::string_view> TypesReferredTo(std::string_view type, const LogicVariableChoices& choices)
{
    std::vector<std::string_view> names;
    if (type == kLogicAssetVariable)
        for (const AssetTypeName& asset : kAssetTypeNames)
            names.push_back(asset.Name);
    if (type == kLogicDataVariable)
        for (const DataAssetTypeRegistration& data : choices.DataTypes)
            names.push_back(data.Name);
    return names;
}

// What a value of one kind says of itself means nothing to another.
bool SetKind(JsonValue& variable, const LogicVariableChoices& choices, std::string_view chosen)
{
    const DataFieldSchema types = LogicVariableTypeField();
    const auto type = std::ranges::find_if(types.EnumChoices, [chosen](const DataEnumChoice& each) {
        return each.Value == chosen || each.DisplayName == chosen;
    });
    if (type == types.EnumChoices.end())
        return false;
    if (ReadMemberString(variable, kType) == type->Value)
        return true;
    for (const std::string_view member : { kChoices, kOf, kStarts })
        EraseMember(variable, member);
    SetMember(variable, kType, JsonValue(type->Value));
    if (type->Value == kLogicChoiceVariable)
        SetMember(variable, kChoices, JsonNamesFromText("one, other"));
    if (const std::vector<std::string_view> referred = TypesReferredTo(type->Value, choices); !referred.empty())
        SetMember(variable, kOf, JsonValue(std::string(referred.front())));
    return true;
}

bool SetChoices(JsonValue& variable, std::string_view text)
{
    JsonValue names = JsonNamesFromText(text);
    if (names.AsArray().empty())
        return false;
    SetMember(variable, kChoices, std::move(names));
    return true;
}

bool SetReferredType(JsonValue& variable, const LogicVariableChoices& choices, std::string_view name)
{
    const std::vector<std::string_view> offered = TypesReferredTo(ReadMemberString(variable, kType), choices);
    if (std::ranges::find(offered, name) == offered.end())
        return false;
    if (ReadMemberString(variable, kOf) != name)
        EraseMember(variable, kStarts);
    SetMember(variable, kOf, JsonValue(std::string(name)));
    return true;
}

bool SetStart(JsonValue& variable, const AuthoringNames& names, std::string_view part, std::string_view value)
{
    const std::optional<DataFieldSchema> field = LogicVariableFieldOf(variable);
    if (!field)
        return false;
    const DataFieldSchema start = StartField(*field);
    std::optional<JsonValue> edited =
        EditedAuthoredValue({ .Field = start, .Names = names }, FindMember(variable, kStarts), part, value);
    if (!edited)
        return false;
    if (edited->IsNull())
        EraseMember(variable, kStarts);
    else
        SetMember(variable, kStarts, std::move(*edited));
    return true;
}
} // namespace

std::optional<DataFieldSchema> LogicVariableFieldOf(const JsonValue& variable)
{
    std::vector<AssetRef> assets;
    std::vector<std::string> problems;
    DataFieldSchema field;
    return variable.IsObject() && ReadLogicVariableType(variable, {}, field, { assets, problems })
        ? std::optional(std::move(field))
        : std::nullopt;
}

void AppendLogicVariableRows(const JsonValue& variable, const LogicVariableChoices& choices, PropertyNode& card)
{
    const std::string type = ReadMemberString(variable, kType);
    const auto key = [&card](std::string_view member) { return card.Key + "." + std::string(member); };
    if (type == kLogicChoiceVariable)
        card.Children.push_back(TextProperty(key(kChoices), "Choices", ReadMemberNames(variable, kChoices),
                                             "What it may be, separated by commas."));
    if (std::vector<std::string_view> referred = TypesReferredTo(type, choices); !referred.empty())
        card.Children.push_back(
            OpenChoiceProperty(key(kOf), "Of type", std::move(referred), ReadMemberString(variable, kOf)));
    if (const std::optional<DataFieldSchema> field = LogicVariableFieldOf(variable))
    {
        const DataFieldSchema start = StartField(*field);
        card.Children.push_back(AuthoredValueRow(key(kStarts), { .Field = start, .Names = choices.AtStart },
                                                 FindMember(variable, kStarts)));
    }
}

bool SetLogicVariable(JsonValue& variable, const LogicVariableChoices& choices, std::string_view key,
                      std::string_view value)
{
    if (key == kType)
        return SetKind(variable, choices, value);
    if (key == kChoices)
        return ReadMemberString(variable, kType) == kLogicChoiceVariable && SetChoices(variable, value);
    if (key == kOf)
        return SetReferredType(variable, choices, value);
    return key.starts_with(kStartsPart) && SetStart(variable, choices.AtStart, key.substr(kStartsPart.size()), value);
}
