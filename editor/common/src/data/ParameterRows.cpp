#include "data/ParameterRows.h"

#include "data/DataInheritance.h"
#include "data/DataPath.h"
#include "data/DataProperties.h"
#include "json/JsonObjectEdit.h"
#include "properties/SettingProperties.h"

#include <core/assets/AssetRefCodec.h>
#include <core/metadata/DataSchema.h>
#include <core/text/ValueText.h>

#include <algorithm>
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
}

class Rows
{
public:
    Rows(const ParameterList& list, const DataInheritance* inheritance)
        : List(list)
        , Inheritance(inheritance)
    {
    }

    [[nodiscard]] std::vector<PropertyNode> All() const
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
        const std::string standing = Stand(row, parameter, element != nullptr);
        row.Descriptor.Tooltip =
            parameter.Summary.empty() ? standing : std::format("{} — {}", standing, parameter.Summary);
        rows.push_back(std::move(row));
        if (element != nullptr && passedOn == nullptr)
            AppendProblem(rows, *element, parameter.Key);
    }

    // Marks a row changed here and offers the way back; returns where its value comes from.
    std::string Stand(PropertyNode& row, const AuthoredParameter& parameter, bool given) const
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
        row.Descriptor.Changed = true;
        row.Descriptor.Verbs.push_back(
            { .Id = "revert", .Label = back.empty() ? std::string("Back to none") : std::format("Back to {}", back) });
        return "changed here";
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

std::string DeclaringAsset(const JsonValue& record, const DataFieldSchema& list)
{
    const JsonValue* named = FindDataValue(record, std::format("{}.{}", kDataPathRoot, list.Reference.ParametersOf));
    const std::optional<AssetRef> ref = named != nullptr ? AssetRefFromJson(*named) : std::nullopt;
    return ref ? ref->Path : std::string{};
}

PropertyNode ParameterRows(const ParameterList& list, const DataInheritance* inheritance)
{
    PropertyNode group = GroupProperty(list.Path, DataFieldDisplayName(list.Field), Rows(list, inheritance).All());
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
                   std::string_view text, bool inherited)
{
    AuthoredParameterValue given{ .Key = parameter.Key };
    if (parameter.Type == AuthoredParameterType::Number)
        given.Value = ParseNumber(text);
    else
        given.Text = std::string(text);
    if (!AuthoredParameterProblem({ &parameter, 1 }, given).empty())
        return false;
    JsonValue value = given.Value ? JsonValue(*given.Value) : JsonValue(*given.Text);

    JsonValue* element = list.IsObject() ? list.Find(parameter.Key) : FindKeyedElement(list, field, parameter.Key);
    if (element == nullptr && list.IsObject())
    {
        list.AsObject().emplace_back(parameter.Key, JsonValue());
        element = &list.AsObject().back().second;
    }
    else if (element == nullptr && list.IsArray())
        element = &list.AsArray().emplace_back();
    if (element == nullptr)
        return false;
    if (!element->IsObject())
    {
        *element = JsonValue(JsonValue::Object{});
        if (!inherited || list.IsArray())
            SetMember(*element, ArrayMergeKey(field)->Key, JsonValue(parameter.Key));
    }
    SetMember(*element, ValueMember(parameter), std::move(value));
    return true;
}
