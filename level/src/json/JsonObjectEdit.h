#pragma once

#include <core/json/JsonValue.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

// In-place edits to one authored JSON object's named members: no traversal,
// no paths, no schema.

[[nodiscard]] inline JsonValue* FindMember(JsonValue& object, std::string_view key)
{
    return object.IsObject() ? object.Find(key) : nullptr;
}

[[nodiscard]] inline const JsonValue* FindMember(const JsonValue& object, std::string_view key)
{
    return object.IsObject() ? object.Find(key) : nullptr;
}

[[nodiscard]] inline std::string ReadMemberString(const JsonValue& object, std::string_view key)
{
    const JsonValue* value = FindMember(object, key);
    return value != nullptr && value->IsString() ? value->AsString() : std::string{};
}

// The first of `entries`, a table with a row for each way an object may be written, whose `Member` this one has.
template <typename Entries>
[[nodiscard]] auto EntryByMember(const Entries& entries, const JsonValue& object)
{
    const auto found = std::ranges::find_if(
        entries, [&](const auto& entry) { return FindMember(object, entry.Member) != nullptr; });
    return found != std::ranges::end(entries) ? &*found : nullptr;
}

// What an authored list holds: nothing when it is absent or no list.
[[nodiscard]] inline const JsonValue::Array& JsonElementsOf(const JsonValue* list)
{
    static const JsonValue::Array kNone;
    return list != nullptr && list->IsArray() ? list->AsArray() : kNone;
}

// Whether a flag is there and set.
[[nodiscard]] inline bool IsJsonTrue(const JsonValue* flag)
{
    return flag != nullptr && flag->IsBool() && flag->AsBool();
}

// The names in the list under `key`, separated by commas.
[[nodiscard]] inline std::string ReadMemberNames(const JsonValue& object, std::string_view key)
{
    std::string text;
    const JsonValue* names = FindMember(object, key);
    if (names == nullptr || !names->IsArray())
        return text;
    for (const JsonValue& name : names->AsArray())
        if (name.IsString())
            text += (text.empty() ? "" : ", ") + name.AsString();
    return text;
}

// Names separated by commas as a list, the reverse of ReadMemberNames.
[[nodiscard]] inline JsonValue JsonNamesFromText(std::string_view text)
{
    JsonValue::Array names;
    std::size_t start = 0;
    while (start <= text.size())
    {
        const std::size_t comma = std::min(text.find(',', start), text.size());
        std::string_view name = text.substr(start, comma - start);
        while (!name.empty() && name.front() == ' ')
            name.remove_prefix(1);
        while (!name.empty() && name.back() == ' ')
            name.remove_suffix(1);
        if (!name.empty())
            names.emplace_back(std::string(name));
        start = comma + 1;
    }
    return JsonValue(std::move(names));
}

inline void SetMember(JsonValue& object, std::string_view key, JsonValue value)
{
    if (!object.IsObject())
        object = JsonValue(JsonValue::Object{});
    if (JsonValue* existing = object.Find(key))
        *existing = std::move(value);
    else
        object.AsObject().emplace_back(std::string(key), std::move(value));
}

// Removing rather than blanking: an empty member still serializes, and a
// binding that kept the slots of a shape it no longer uses would not compile.
inline void EraseMember(JsonValue& object, std::string_view key)
{
    if (!object.IsObject())
        return;
    auto& members = object.AsObject();
    members.erase(std::remove_if(members.begin(), members.end(),
        [key](const auto& item) { return item.first == key; }), members.end());
}

// Under `key` in the object under `member`, which is there only while something is in it. Null takes `key` away.
inline void SetMemberIn(JsonValue& object, std::string_view member, std::string_view key, JsonValue value)
{
    const JsonValue* written = FindMember(std::as_const(object), member);
    JsonValue inner = written != nullptr && written->IsObject() ? *written : JsonValue(JsonValue::Object{});
    if (value.IsNull())
        EraseMember(inner, key);
    else
        SetMember(inner, key, std::move(value));
    if (inner.AsObject().empty())
        EraseMember(object, member);
    else
        SetMember(object, member, std::move(inner));
}
