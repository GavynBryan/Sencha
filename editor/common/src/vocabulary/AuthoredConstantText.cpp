#include "vocabulary/AuthoredConstantText.h"

#include "json/JsonObjectEdit.h"
#include "properties/SettingProperties.h"

#include <format>

const JsonValue& UnwrappedAuthoredConstant(const JsonValue& argument)
{
    const JsonValue* held = FindMember(argument, "const");
    return held != nullptr ? *held : argument;
}

std::string AuthoredConstantText(const JsonValue& argument)
{
    const JsonValue& held = UnwrappedAuthoredConstant(argument);
    for (const std::string_view member : { "tag", "data", "asset" })
        if (const JsonValue* named = FindMember(argument, member); named != nullptr && named->IsString())
            return named->AsString();
    if (held.IsNumber())
        return NumberText(held.AsNumber());
    if (held.IsBool())
        return held.AsBool() ? "true" : "false";
    if (held.IsString())
        return held.AsString();
    if (held.IsArray())
    {
        std::string text;
        for (const JsonValue& component : held.AsArray())
            text += std::format("{}{}", text.empty() ? "" : ", ", component.IsNumber() ? component.AsNumber() : 0.0);
        return text;
    }
    return {};
}

JsonValue DefaultAuthoredConstant(const DataFieldSchema& field)
{
    const DataFieldKind kind = UnwrapDataField(field).Kind;
    if (IsNumberKind(kind))
        return *AuthoredConstantFromText(field, "0");
    if (kind == DataFieldKind::Bool)
        return *AuthoredConstantFromText(field, "false");
    if (kind == DataFieldKind::Vector)
    {
        const std::string& widget = UnwrapDataField(field).Editor.Widget;
        if (widget == "direction")
            return *AuthoredConstantFromText(field, "0, 0, 1");
        return *AuthoredConstantFromText(field, widget == "color" ? "1, 1, 1" : "0, 0, 0");
    }
    const std::vector<DataEnumChoice>& choices = UnwrapDataField(field).EnumChoices;
    return *AuthoredConstantFromText(field, choices.empty() ? std::string_view() : choices.front().Value);
}
