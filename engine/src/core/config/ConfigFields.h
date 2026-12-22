#pragma once

#include <core/json/JsonValue.h>

#include <format>
#include <string>
#include <string_view>

// Optional members of a config section. A member left out keeps what `out` has; one of the
// wrong type is false, with `error` naming the section and the member.

inline bool ReadConfigString(const JsonValue& section, std::string_view sectionName, const char* key, std::string& out,
                             std::string& error)
{
    const JsonValue* value = section.Find(key);
    if (value == nullptr)
        return true;
    if (!value->IsString())
    {
        error = std::format("{} config: '{}' must be a string", sectionName, key);
        return false;
    }
    out = value->AsString();
    return true;
}

inline bool ReadConfigBool(const JsonValue& section, std::string_view sectionName, const char* key, bool& out,
                           std::string& error)
{
    const JsonValue* value = section.Find(key);
    if (value == nullptr)
        return true;
    if (!value->IsBool())
    {
        error = std::format("{} config: '{}' must be a boolean", sectionName, key);
        return false;
    }
    out = value->AsBool();
    return true;
}

inline bool ReadConfigNumber(const JsonValue& section, std::string_view sectionName, const char* key, float& out,
                             std::string& error)
{
    const JsonValue* value = section.Find(key);
    if (value == nullptr)
        return true;
    if (!value->IsNumber())
    {
        error = std::format("{} config: '{}' must be a number", sectionName, key);
        return false;
    }
    out = static_cast<float>(value->AsNumber());
    return true;
}
