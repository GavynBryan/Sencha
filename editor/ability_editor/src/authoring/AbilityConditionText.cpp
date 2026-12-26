#include "authoring/AbilityConditionText.h"

#include "json/JsonObjectEdit.h"

#include <authored/AuthoredComparison.h>

#include <array>
#include <format>
#include <string_view>
#include <utility>

namespace
{
// In the order of kAuthoredCompareNames.
constexpr std::array<std::string_view, kAuthoredCompareNames.size()> kCompareSymbols{
    "\xE2\x89\xA5", "\xE2\x89\xA4", ">", "<", "=", "\xE2\x89\xA0",
};

std::string Number(const JsonValue& value)
{
    return value.IsNumber() ? std::format("{}", value.AsNumber()) : std::string("?");
}

std::string LocalName(const JsonValue& data, std::string_view key)
{
    if (const JsonValue* locals = FindMember(data, "locals"); locals != nullptr && locals->IsArray())
        for (const JsonValue& local : locals->AsArray())
            if (ReadMemberString(local, "key") == key)
            {
                const std::string name = ReadMemberString(local, "name");
                return name.empty() ? std::string(key) : name;
            }
    return std::string(key);
}

// An argument-shaped value: a local (and field), a port, a parameter, or a constant.
std::string ValueText(const JsonValue& data, const JsonValue& value)
{
    if (value.IsNumber())
        return Number(value);
    if (const std::string local = ReadMemberString(value, "local"); !local.empty())
    {
        const std::string field = ReadMemberString(value, "field");
        return field.empty() ? LocalName(data, local) : std::format("{}.{}", LocalName(data, local), field);
    }
    if (const std::string port = ReadMemberString(value, "port"); !port.empty())
        return port;
    for (const std::string_view named : { "param", "tag", "const", "entity", "data", "asset" })
        if (const std::string text = ReadMemberString(value, named); !text.empty())
            return text;
    if (const JsonValue* constant = FindMember(value, "const"))
        return constant->IsBool() ? (constant->AsBool() ? "true" : "false") : Number(*constant);
    return "?";
}

std::string Compared(const JsonValue& data, const JsonValue& body)
{
    std::string text;
    for (std::size_t i = 0; i < kAuthoredCompareNames.size(); ++i)
        if (const JsonValue* bound = FindMember(body, kAuthoredCompareNames[i].Name))
            text += std::format("{}{} {}", text.empty() ? "" : ", ", kCompareSymbols[i], ValueText(data, *bound));
    return text;
}

// A tag query, with the tag parameters it names beside the tags.
std::string Tags(const JsonValue& query)
{
    constexpr std::pair<std::string_view, std::string_view> kClauses[] = {
        { "all", "has " },   { "all_params", "has " },   { "any", "any of " },
        { "none", "not " },  { "none_params", "not " },
    };
    std::string text;
    for (const auto& [clause, lead] : kClauses)
        if (const std::string names = ReadMemberNames(query, clause); !names.empty())
            text += std::format("{}{}{}", text.empty() ? "" : "; ", lead, names);
    return text.empty() ? std::string("any tags") : text;
}

std::string Joined(const JsonValue& data, const JsonValue* children, std::string_view separator)
{
    std::string text;
    if (children != nullptr && children->IsArray())
        for (const JsonValue& child : children->AsArray())
            text += std::format("{}{}", text.empty() ? "" : separator, AbilityConditionText(data, child));
    return std::format("({})", text);
}

using ConditionBodyText = std::string (*)(const JsonValue& data, const JsonValue& body);

std::string EntityText(const JsonValue& data, const JsonValue& body)
{
    const JsonValue* of = FindMember(body, "of");
    std::string text = std::format("entity({})", of != nullptr ? ValueText(data, *of) : std::string("?"));
    if (const std::string has = ReadMemberNames(body, "has"); !has.empty())
        text += " has " + has;
    if (const JsonValue* tags = FindMember(body, "tags"))
        text += " " + Tags(*tags);
    return text;
}

std::string QueryText(const JsonValue& data, const JsonValue& body)
{
    const std::string compared = Compared(data, body);
    return std::format("query {}{}{}", ReadMemberString(body, "name"), compared.empty() ? "" : " ", compared);
}

std::string ComparedValueText(const JsonValue& data, const JsonValue& body)
{
    const JsonValue* of = FindMember(body, "of");
    return std::format("{} {}", of != nullptr ? ValueText(data, *of) : std::string("?"), Compared(data, body));
}

std::string LocalNameIn(const JsonValue& data, const JsonValue& body)
{
    return body.IsString() ? LocalName(data, body.AsString()) : std::string("?");
}

// By the member that says what kind a condition is.
constexpr std::pair<std::string_view, ConditionBodyText> kConditionTexts[] = {
    { "tags", [](const JsonValue&, const JsonValue& body) { return Tags(body); } },
    { "attribute", [](const JsonValue& data, const JsonValue& body) {
         return std::format("{} {}", ReadMemberString(body, "name"), Compared(data, body)); } },
    { "local", [](const JsonValue& data, const JsonValue& body) {
         return std::format("{} {}", LocalName(data, ReadMemberString(body, "of")), Compared(data, body)); } },
    { "hit", [](const JsonValue& data, const JsonValue& body) { return LocalNameIn(data, body) + " struck"; } },
    { "target_lost", [](const JsonValue& data, const JsonValue& body) { return LocalNameIn(data, body) + " lost"; } },
    { "entity", EntityText },
    { "phase_ticks", [](const JsonValue& data, const JsonValue& body) { return "phase ticks " + Compared(data, body); } },
    { "pulse", [](const JsonValue& data, const JsonValue& body) { return "pulse " + Compared(data, body); } },
    { "input", [](const JsonValue&, const JsonValue& body) {
         return std::string(body.IsString() && body.AsString() == "held" ? "input held" : "input not held"); } },
    { "query", QueryText },
    { "compare", ComparedValueText },
    { "all", [](const JsonValue& data, const JsonValue& body) { return "all " + Joined(data, &body, " and "); } },
    { "any", [](const JsonValue& data, const JsonValue& body) { return "any " + Joined(data, &body, " or "); } },
    { "not", [](const JsonValue& data, const JsonValue& body) {
         return std::format("not ({})", AbilityConditionText(data, body)); } },
};
} // namespace

std::string AbilityConditionText(const JsonValue& data, const JsonValue& condition)
{
    for (const auto& [member, text] : kConditionTexts)
        if (const JsonValue* body = FindMember(condition, member))
            return text(data, *body);
    return "condition";
}
