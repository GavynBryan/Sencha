#include "document/CleanupGroups.h"

#include <algorithm>
#include <format>
#include <set>

const CleanupGroup* CleanupGroups::Find(CleanupGroupId id) const
{
    const auto found = std::ranges::find(Groups, id, &CleanupGroup::Id);
    return found != Groups.end() ? &*found : nullptr;
}

const CleanupGroup* CleanupGroups::FindByName(std::string_view name) const
{
    const auto found = std::ranges::find(Groups, name, &CleanupGroup::Name);
    return found != Groups.end() ? &*found : nullptr;
}

CleanupGroupId CleanupGroups::NextId() const
{
    std::uint32_t highest = 0;
    for (const CleanupGroup& group : Groups)
        highest = std::max(highest, group.Id.Value);
    return CleanupGroupId{ highest + 1 };
}

std::string CleanupGroups::UnusedName() const
{
    for (std::size_t n = 1;; ++n)
        if (std::string name = std::format("Group {}", n); FindByName(name) == nullptr)
            return name;
}

JsonValue WriteCleanupGroups(const CleanupGroups& groups)
{
    JsonValue::Array array;
    for (const CleanupGroup& group : groups.Groups)
        array.push_back(JsonValue(JsonValue::Object{
            { "id", JsonValue(static_cast<double>(group.Id.Value)) },
            { "name", JsonValue(group.Name) },
            { "trims_against_main", JsonValue(group.TrimsAgainstMain) },
        }));
    return JsonValue(std::move(array));
}

std::optional<CleanupGroups> ReadCleanupGroups(const JsonValue& json, std::string& error)
{
    if (!json.IsArray())
    {
        error = "must be a list";
        return std::nullopt;
    }
    CleanupGroups groups;
    std::set<std::uint32_t> ids;
    std::set<std::string> names;
    for (const JsonValue& entry : json.AsArray())
    {
        const JsonValue* id = entry.Find("id");
        const JsonValue* name = entry.Find("name");
        const JsonValue* trims = entry.Find("trims_against_main");
        if (id == nullptr || !id->IsNumber() || id->AsNumber() < 1.0 || id->AsNumber() > 4294967295.0
            || id->AsNumber() != static_cast<double>(static_cast<std::uint32_t>(id->AsNumber())))
        {
            error = "a group needs a whole positive id";
            return std::nullopt;
        }
        if (name == nullptr || !name->IsString() || name->AsString().empty())
        {
            error = "a group needs a name";
            return std::nullopt;
        }
        if (trims != nullptr && !trims->IsBool())
        {
            error = "trims_against_main must be true or false";
            return std::nullopt;
        }
        CleanupGroup group{ CleanupGroupId{ static_cast<std::uint32_t>(id->AsNumber()) }, name->AsString(),
                            trims != nullptr && trims->AsBool() };
        if (!ids.insert(group.Id.Value).second || !names.insert(group.Name).second)
        {
            error = std::format("two groups share the id {} or the name '{}'", group.Id.Value, group.Name);
            return std::nullopt;
        }
        groups.Groups.push_back(std::move(group));
    }
    return groups;
}
