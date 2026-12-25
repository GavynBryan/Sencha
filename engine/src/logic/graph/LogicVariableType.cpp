#include <logic/graph/LogicVariableType.h>

#include <core/assets/AssetRef.h>

#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace
{
struct VariableType
{
    std::string_view Name;
    std::string_view Label;
    DataFieldKind Kind = DataFieldKind::Float;
};

constexpr std::array<VariableType, 10> kVariableTypes = { {
    { "number", "Number", DataFieldKind::Float },
    { "integer", "Whole number", DataFieldKind::Int },
    { "bool", "True or false", DataFieldKind::Bool },
    { "string", "Text", DataFieldKind::String },
    { kLogicChoiceVariable, "Choice", DataFieldKind::Enum },
    { "tag", "Tag", DataFieldKind::GameplayTag },
    { "entity", "Entity", DataFieldKind::Entity },
    { "vector", "Vector", DataFieldKind::Vector },
    { kLogicAssetVariable, "Asset", DataFieldKind::AssetRef },
    { kLogicDataVariable, "Data asset", DataFieldKind::DataAssetRef },
} };

bool ReadChoices(const JsonValue& authored, std::string_view where, DataFieldSchema& out,
                 const AuthoredDescReading& reading)
{
    std::vector<std::string> choices;
    if (!reading.Names(authored.Find("choices"), where, choices))
        return false;
    if (choices.empty())
        return reading.Refuse(where, "'choices' lists what it may be");
    for (std::string& choice : choices)
        out.EnumChoices.push_back({ .Value = choice, .DisplayName = choice, .Description = {} });
    return true;
}

bool ReadReferenceType(const JsonValue& authored, std::string_view where, DataFieldSchema& out,
                       const AuthoredDescReading& reading)
{
    std::string type;
    if (!reading.Name(authored, "of", "a type", where, type))
        return false;
    if (out.Kind == DataFieldKind::DataAssetRef)
        out.Reference.DataSubtype = type;
    else if (!AssetTypeFromString(type, out.Reference.AssetTypeFilter))
        return reading.Refuse(where, "'of' is a type of asset");
    return true;
}
} // namespace

DataFieldSchema LogicVariableTypeField()
{
    DataFieldSchema field = MakeDataField(DataFieldKind::Enum, "type", "Type", "What kind of value it keeps.");
    for (const VariableType& type : kVariableTypes)
        field.EnumChoices.push_back(
            { .Value = std::string(type.Name), .DisplayName = std::string(type.Label), .Description = {} });
    return field;
}

bool ReadLogicVariableType(const JsonValue& authored, std::string_view where, DataFieldSchema& out,
                           const AuthoredDescReading& reading)
{
    const auto type = std::ranges::find(kVariableTypes, AuthoredTextMember(authored, "type"), &VariableType::Name);
    if (type == kVariableTypes.end())
        return reading.Refuse(where, "'type' is the kind of value it keeps");
    out = MakeDataField(type->Kind, AuthoredTextMember(authored, "key"), {});
    const bool chosen = type->Kind == DataFieldKind::Enum;
    const bool reference = type->Kind == DataFieldKind::AssetRef || type->Kind == DataFieldKind::DataAssetRef;
    if ((!chosen && authored.Find("choices") != nullptr) || (!reference && authored.Find("of") != nullptr))
        return reading.Refuse(where, "'choices' is for a choice, and 'of' for an asset or data");
    return (!chosen || ReadChoices(authored, where, out, reading))
        && (!reference || ReadReferenceType(authored, where, out, reading));
}
