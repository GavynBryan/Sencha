#include "data/ParameterRows.h"

#include "data/DataInheritance.h"
#include "data/DataPath.h"
#include "data/DataProperties.h"
#include "json/JsonObjectEdit.h"
#include "properties/SettingProperties.h"

#include <core/metadata/DataSchema.h>
#include <core/text/ValueText.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <utility>

namespace
{
std::string_view ValueMember(const AuthoredParameter& parameter)
{
    return parameter.Type == AuthoredParameterType::Number ? "value" : "text";
}

std::string DefaultText(const AuthoredParameter& parameter)
{
    return parameter.Type == AuthoredParameterType::Number ? std::format("{}", parameter.Default)
                                                           : parameter.DefaultText;
}

std::string TextOf(const JsonValue& value)
{
    if (const std::string* parameter = DataParameterName(value))
        return std::format("parameter '{}'", *parameter);
    return value.IsNumber() ? std::format("{}", value.AsNumber()) : value.IsString() ? value.AsString() : std::string{};
}

const JsonValue* GivenValue(const JsonValue* element, std::string_view member)
{
    return element != nullptr ? FindMember(*element, member) : nullptr;
}

AuthoredParameterValue ReadGiven(const JsonValue& element, std::string key)
{
    AuthoredParameterValue given{ .Key = std::move(key) };
    if (const JsonValue* number = GivenValue(&element, "value"); number != nullptr && number->IsNumber())
        given.Value = number->AsNumber();
    if (const JsonValue* text = GivenValue(&element, "text"); text != nullptr && text->IsString())
        given.Text = text->AsString();
    return given;
}

void Describe(PropertyNode& row, const AuthoredParameter& parameter)
{
    const std::string& name = parameter.Label.empty() ? parameter.Key : parameter.Label;
    row.Descriptor.Label = parameter.Units.empty() ? name : std::format("{} ({})", name, parameter.Units);
    row.Descriptor.Kind = parameter.Type == AuthoredParameterType::Number ? PropertyKind::Number : PropertyKind::Text;
    if (parameter.Min && parameter.Max)
    {
        row.Descriptor.Min = *parameter.Min;
        row.Descriptor.Max = *parameter.Max;
    }
    row.Descriptor.Step = parameter.Whole ? 1.0 : 0.0;
}

// What `text` reads as, as near as the parameter may be to it: a drag stops at a limit.
std::optional<double> NearestAllowed(const AuthoredParameter& parameter, std::string_view text)
{
    std::optional<double> number = ParseNumber(text);
    if (!number)
        return std::nullopt;
    if (parameter.Whole)
        number = std::round(*number);
    if (parameter.Min)
        number = std::max(*number, *parameter.Min);
    if (parameter.Max)
        number = std::min(*number, *parameter.Max);
    return number;
}

// The element a list, or a variant's patch by key, holds under `key`; null in neither.
JsonValue* FindOrAddElement(JsonValue& list, const DataFieldSchema& field, const std::string& key)
{
    JsonValue* element = list.IsObject() ? list.Find(key) : FindKeyedElement(list, field, key);
    if (element != nullptr)
        return element;
    if (list.IsObject())
        return &list.AsObject().emplace_back(key, JsonValue()).second;
    return list.IsArray() ? &list.AsArray().emplace_back() : nullptr;
}

class SettingRowBuilder
{
public:
    SettingRowBuilder(const ParameterList& list, const DataInheritance* inheritance)
        : List(list)
        , Inheritance(inheritance)
    {
    }

    [[nodiscard]] std::vector<PropertyNode> Build() const
    {
        std::vector<PropertyNode> rows;
        for (const AuthoredParameter& parameter : List.Declared)
            AppendDeclared(rows, parameter);
        AppendUndeclared(rows);
        return rows;
    }

private:
    [[nodiscard]] std::string RowKey(std::string_view key) const { return std::format("{}{{{}}}", List.Path, key); }

    void AppendDeclared(std::vector<PropertyNode>& rows, const AuthoredParameter& parameter) const
    {
        const JsonValue* element = List.Given != nullptr ? FindKeyedElement(*List.Given, List.Field, parameter.Key)
                                                         : nullptr;
        const JsonValue* given = GivenValue(element, ValueMember(parameter));
        PropertyNode row;
        row.Key = RowKey(parameter.Key);
        Describe(row, parameter);
        row.Value = given != nullptr ? TextOf(*given) : DefaultText(parameter);
        const std::string* passedOn = given != nullptr ? DataParameterName(*given) : nullptr;
        if (passedOn != nullptr)
            ShowSetByParameter(row, *passedOn);
        const std::string source = MarkWhereItComesFrom(row, parameter, element != nullptr, passedOn != nullptr);
        row.Descriptor.Tooltip =
            parameter.Summary.empty() ? source : std::format("{} — {}", source, parameter.Summary);
        rows.push_back(std::move(row));
        if (element != nullptr && passedOn == nullptr)
            AppendProblem(rows, *element, parameter.Key);
    }

    // Marks a row changed here and offers the way back; returns where its value comes from.
    // One `passedOn` takes its value from a parameter of the document's own, so it is wired and not changed.
    std::string MarkWhereItComesFrom(PropertyNode& row, const AuthoredParameter& parameter, bool given,
                                     bool passedOn) const
    {
        const JsonValue* inherited = Inheritance != nullptr ? Inheritance->InheritedAt(row.Key) : nullptr;
        const JsonValue* inheritedValue = GivenValue(inherited, ValueMember(parameter));
        const CompositionOrigin* origin = Inheritance != nullptr && given ? OriginOf(row.Key, parameter) : nullptr;
        const bool fromElsewhere = origin != nullptr && origin->Layer != CompositionLayer::Local;
        const bool takenAway = !given && inherited != nullptr;
        if (fromElsewhere)
            return DataOriginText(*origin);
        if (!given && !takenAway)
            return std::format("as {} has it", List.Asset);
        const std::string back = inheritedValue != nullptr ? TextOf(*inheritedValue) : DefaultText(parameter);
        const std::string_view shown = back.empty() ? std::string_view("none") : std::string_view(back);
        row.Descriptor.Changed = !passedOn;
        row.Descriptor.Verbs.push_back(
            { .Id = "revert", .Label = std::format("{} {}", passedOn ? "Always use" : "Back to", shown) });
        return passedOn ? "passed on" : "changed here";
    }

    [[nodiscard]] const CompositionOrigin* OriginOf(const std::string& key, const AuthoredParameter& parameter) const
    {
        const CompositionOrigin* value = Inheritance->OriginOf(std::format("{}.{}", key, ValueMember(parameter)));
        return value != nullptr ? value : Inheritance->OriginOf(key);
    }

    void AppendUndeclared(std::vector<PropertyNode>& rows) const
    {
        const DataFieldSchema* keyField = ArrayMergeKey(List.Field);
        if (List.Given == nullptr || !List.Given->IsArray() || keyField == nullptr)
            return;
        for (const JsonValue& element : List.Given->AsArray())
        {
            const std::string key = ReadMemberString(element, keyField->Key);
            if (key.empty() || std::ranges::find(List.Declared, key, &AuthoredParameter::Key) != List.Declared.end())
                continue;
            const JsonValue* number = GivenValue(&element, "value");
            const JsonValue* value = number != nullptr ? number : GivenValue(&element, "text");
            PropertyNode row = NoteProperty(RowKey(key), key, value != nullptr ? TextOf(*value) : std::string{});
            row.Descriptor.Verbs.push_back({ .Id = "remove", .Label = "Remove", .Removes = true });
            rows.push_back(std::move(row));
            AppendProblem(rows, element, key);
        }
    }

    void AppendProblem(std::vector<PropertyNode>& rows, const JsonValue& element, const std::string& key) const
    {
        const std::string problem = AuthoredParameterProblem(List.Declared, ReadGiven(element, key));
        if (!problem.empty())
            rows.push_back(NoteProperty(RowKey(key) + kDataProblemSuffix, "Problem",
                                        std::format("'{}' {}", key, problem)));
    }

    const ParameterList& List;
    const DataInheritance* Inheritance;
};
} // namespace

PropertyNode ParameterRows(const ParameterList& list, const DataInheritance* inheritance)
{
    PropertyNode group = GroupProperty(list.Path, DataFieldDisplayName(list.Field), SettingRowBuilder(list, inheritance).Build());
    group.Descriptor.Tooltip = list.Field.Summary;
    return group;
}

void ShowSetByParameter(PropertyNode& row, std::string_view parameter)
{
    row.Descriptor.Kind = PropertyKind::Text;
    row.Descriptor.ReadOnly = true;
    row.Value = std::format("parameter '{}'", parameter);
}

bool GiveParameter(JsonValue& list, const DataFieldSchema& field, const AuthoredParameter& parameter,
                   std::string_view text, const JsonValue* inherited)
{
    AuthoredParameterValue given{ .Key = parameter.Key };
    if (parameter.Type == AuthoredParameterType::Number)
        given.Value = NearestAllowed(parameter, text);
    else
        given.Text = std::string(text);
    if (!AuthoredParameterProblem({ &parameter, 1 }, given).empty())
        return false;
    JsonValue value = given.Value ? JsonValue(*given.Value) : JsonValue(*given.Text);

    JsonValue* element = FindOrAddElement(list, field, parameter.Key);
    if (element == nullptr)
        return false;
    if (!element->IsObject())
    {
        *element = JsonValue(JsonValue::Object{});
        if (inherited == nullptr || list.IsArray())
            SetMember(*element, ArrayMergeKey(field)->Key, JsonValue(parameter.Key));
    }
    // One given as the other kind before its declaration changed would hold both.
    const std::string_view other = given.Value ? "text" : "value";
    if (list.IsObject() && GivenValue(inherited, other) != nullptr)
        SetMember(*element, other, JsonValue());
    else
        EraseMember(*element, other);
    SetMember(*element, ValueMember(parameter), std::move(value));
    return true;
}
