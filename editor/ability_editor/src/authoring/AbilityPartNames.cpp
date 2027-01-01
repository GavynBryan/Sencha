#include "authoring/AbilityPartNames.h"

#include "json/JsonObjectEdit.h"

#include <abilities/AbilityValueNames.h>

#include <algorithm>
#include <format>

std::vector<AbilityPart> AbilityPartsIn(const JsonValue& data, std::string_view list)
{
    std::vector<AbilityPart> parts;
    for (const JsonValue& written : JsonElementsOf(FindMember(data, list)))
    {
        const std::string key = ReadMemberString(written, "key");
        const std::string name = ReadMemberString(written, "name");
        parts.push_back({ .Name = name.empty() ? key : name, .Key = key, .Written = &written });
    }
    std::vector<std::string> called;
    for (const AbilityPart& part : parts)
        called.push_back(part.Name);
    for (AbilityPart& part : parts)
        if (std::ranges::count(called, part.Name) > 1)
            part.Name = std::format("{} ({})", part.Name, part.Key);
    return parts;
}

std::optional<AbilityOpKind> AbilityOpKindOf(const JsonValue& op)
{
    return FindMember(op, "lease") != nullptr ? std::optional(AbilityOpKind::Lease)
                                              : FindAbilityNamed(kAbilityOpKindNames, ReadMemberString(op, "op"));
}

std::optional<AbilityLocalType> AbilityTypeOfLocal(const JsonValue& local)
{
    return FindAbilityNamed(kAbilityLocalTypeNames, ReadMemberString(local, "type"));
}

std::optional<AbilityLocalType> AbilityTypeOfLocalNamed(const JsonValue& data, std::string_view key)
{
    for (const JsonValue& local : JsonElementsOf(FindMember(data, "locals")))
        if (ReadMemberString(local, "key") == key)
            return AbilityTypeOfLocal(local);
    return std::nullopt;
}
