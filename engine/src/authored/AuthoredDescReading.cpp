#include <authored/AuthoredDescReading.h>

#include <algorithm>
#include <format>

std::string AuthoredTextMember(const JsonValue& object, std::string_view member)
{
    const JsonValue* value = object.Find(member);
    return value != nullptr && value->IsString() ? value->AsString() : std::string();
}

bool AuthoredDescReading::Refuse(std::string_view where, std::string_view message) const
{
    Errors.push_back(std::format("{}: {}", where, message));
    return false;
}

bool AuthoredDescReading::OnlyMembers(const JsonValue& object, std::span<const std::string_view> allowed,
                                      std::span<const std::string_view> alsoAllowed, std::string_view where) const
{
    bool ok = true;
    for (const auto& [key, value] : object.AsObject())
        if (!std::ranges::contains(allowed, std::string_view(key))
            && !std::ranges::contains(alsoAllowed, std::string_view(key)))
            ok = Refuse(where, std::format("unknown member '{}'", key));
    return ok;
}

bool AuthoredDescReading::Name(const JsonValue& object, std::string_view member, std::string_view noun,
                               std::string_view where, std::string& out) const
{
    out = AuthoredTextMember(object, member);
    return !out.empty() || Refuse(where, std::format("'{}' names {}", member, noun));
}

bool AuthoredDescReading::OptionalName(const JsonValue& object, std::string_view member, std::string_view noun,
                                       std::string_view where, std::string& out) const
{
    return object.Find(member) == nullptr || Name(object, member, noun, where, out);
}

bool AuthoredDescReading::Names(const JsonValue* authored, std::string_view where, std::vector<std::string>& out) const
{
    if (authored == nullptr)
        return true;
    if (!authored->IsArray())
        return Refuse(where, "a list of names");
    for (const JsonValue& name : authored->AsArray())
    {
        if (!name.IsString() || name.AsString().empty())
            return Refuse(where, "a list of names");
        out.push_back(name.AsString());
    }
    return true;
}
