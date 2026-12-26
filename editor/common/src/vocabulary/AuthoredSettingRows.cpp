#include "vocabulary/AuthoredSettingRows.h"

#include "json/JsonObjectEdit.h"
#include "properties/SettingProperties.h"
#include "vocabulary/AuthoredParameterInput.h"

#include <algorithm>
#include <format>
#include <utility>

namespace
{
auto SettingOf(const JsonValue::Array& given, std::string_view parameter)
{
    return std::ranges::find_if(given,
                                [&](const JsonValue& each) { return ReadMemberString(each, "key") == parameter; });
}

std::string SettingText(const JsonValue::Array& given, std::string_view parameter)
{
    const auto setting = SettingOf(given, parameter);
    if (setting == given.end())
        return {};
    const JsonValue* number = FindMember(*setting, "value");
    return number != nullptr && number->IsNumber() ? NumberText(number->AsNumber()) : ReadMemberString(*setting, "text");
}

std::string DefaultNote(const AuthoredParameter& parameter)
{
    const std::string standsFor = AuthoredParameterDefaultText(parameter);
    const std::string left = std::format("Left empty, it is {}.", parameter.Type == AuthoredParameterType::Number
                                                                      ? standsFor
                                                                      : std::format("\"{}\"", standsFor));
    return parameter.Summary.empty() ? left : std::format("{} {}", parameter.Summary, left);
}

// The setting `text` spells, or none when it spells none of the parameter's type.
std::optional<JsonValue> SettingFrom(const AuthoredParameter& parameter, std::string_view text)
{
    const std::optional<AuthoredParameterValue> given = AuthoredParameterValueFrom(parameter, text);
    if (!given)
        return std::nullopt;
    JsonValue setting(JsonValue::Object{ { "key", JsonValue(parameter.Key) } });
    if (given->Value)
        SetMember(setting, "value", JsonValue(*given->Value));
    else
        SetMember(setting, "text", JsonValue(*given->Text));
    return setting;
}
} // namespace

PropertyNode AuthoredSettingsRow(const std::string& key, std::string label, std::string tooltip,
                                 std::span<const AuthoredParameter> declared, const JsonValue* given)
{
    PropertyNode group = GroupProperty(key, std::move(label));
    group.Descriptor.Tooltip = std::move(tooltip);
    const JsonValue::Array& settings = JsonElementsOf(given);
    for (const AuthoredParameter& parameter : declared)
        group.Children.push_back(TextProperty(std::format("{}.{}", key, parameter.Key), AuthoredParameterLabel(parameter),
                                              SettingText(settings, parameter.Key), DefaultNote(parameter)));
    for (const JsonValue& setting : settings)
        if (const std::string name = ReadMemberString(setting, "key");
            std::ranges::find(declared, name, &AuthoredParameter::Key) == declared.end())
            group.Children.push_back(TextProperty(std::format("{}.{}", key, name), name, SettingText(settings, name),
                                                  "Not declared there. Empty it to take it away."));
    return group;
}

std::optional<JsonValue> EditedAuthoredSettings(std::span<const AuthoredParameter> declared, const JsonValue* given,
                                                std::string_view parameter, std::string_view value)
{
    JsonValue::Array settings = JsonElementsOf(given);
    const auto at = SettingOf(settings, parameter) - settings.cbegin();
    const bool set = static_cast<std::size_t>(at) < settings.size();
    if (value.find_first_not_of(' ') == std::string_view::npos)
    {
        if (set)
            settings.erase(settings.begin() + at);
        return settings.empty() ? JsonValue() : JsonValue(std::move(settings));
    }
    const auto found = std::ranges::find(declared, parameter, &AuthoredParameter::Key);
    std::optional<JsonValue> setting = found != declared.end() ? SettingFrom(*found, value) : std::nullopt;
    if (!setting)
        return std::nullopt;
    if (set)
        settings[static_cast<std::size_t>(at)] = std::move(*setting);
    else
        settings.push_back(std::move(*setting));
    return JsonValue(std::move(settings));
}
