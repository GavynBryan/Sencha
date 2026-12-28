#include "vocabulary/AuthoredConstantText.h"

#include "json/JsonObjectEdit.h"
#include "properties/SettingProperties.h"

#include <algorithm>
#include <format>
#include <vector>

namespace
{
double AllowedNumberNearestZero(const DataFieldSchema& field)
{
    const double atLeast = std::max(0.0, field.Numeric.Minimum.value_or(0.0));
    return std::min(atLeast, field.Numeric.Maximum.value_or(atLeast));
}
} // namespace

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
    const DataFieldSchema& shown = UnwrapDataField(field);
    const DataFieldKind kind = shown.Kind;
    if (IsNumberKind(kind))
        return *AuthoredConstantFromText(field, NumberText(AllowedNumberNearestZero(shown)));
    if (kind == DataFieldKind::Bool)
        return *AuthoredConstantFromText(field, "false");
    if (kind == DataFieldKind::Vector)
    {
        std::vector<double> parts(shown.VectorLength, shown.Editor.Widget == "color" ? 1.0 : 0.0);
        if (shown.Editor.Widget == "direction" && !parts.empty())
            parts.back() = 1.0;
        return JsonValue(JsonValue::Object{ { "const", JsonValue(JsonValue::Array(parts.begin(), parts.end())) } });
    }
    const std::vector<DataEnumChoice>& choices = shown.EnumChoices;
    return *AuthoredConstantFromText(field, choices.empty() ? std::string_view() : choices.front().Value);
}
