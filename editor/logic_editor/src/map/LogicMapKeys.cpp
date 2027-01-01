#include "map/LogicMapKeys.h"

#include "data/FollowListElement.h"
#include "json/JsonObjectEdit.h"
#include "logic/LogicGraphKeys.h"

#include <format>
#include <vector>

namespace
{
constexpr std::string_view kStates = "states";

// The keys of the list `element` is in, in its order; empty for one without.
std::vector<std::string> KeysOfItsList(const JsonValue& data, const LogicGraphElement& element)
{
    const JsonValue* owner = IsLogicStateList(element.List)
        ? FindLogicGraphElement(data, { .List = kStates, .Index = element.State })
        : &data;
    std::vector<std::string> keys;
    for (const JsonValue& each : JsonElementsOf(owner != nullptr ? FindMember(*owner, element.List) : nullptr))
        keys.push_back(ReadMemberString(each, "key"));
    return keys;
}

bool IsToldByKey(const JsonValue& data, const LogicGraphElement& element)
{
    const std::vector<std::string> keys = KeysOfItsList(data, element);
    return element.Index < keys.size() && NamesOnlyOne(keys, keys[element.Index])
        && keys[element.Index].find_first_of("{}#") == std::string_view::npos;
}
} // namespace

std::string LogicMapKey(const JsonValue& data, const LogicGraphElement& element, std::string_view outlet)
{
    const bool inState = IsLogicStateList(element.List);
    const bool named = IsToldByKey(data, element)
        && (!inState || IsToldByKey(data, { .List = kStates, .Index = element.State }));
    const std::string path = named ? LogicGraphElementPathByKey(data, element) : LogicGraphElementPath(element);
    return outlet.empty() ? path : std::format("{}#{}", path, outlet);
}

std::optional<LogicMapPart> ParseLogicMapKey(const JsonValue& data, std::string_view key)
{
    const std::size_t hash = key.find('#');
    const std::optional<LogicGraphKey> named = ParseLogicGraphKey(data, key.substr(0, hash));
    if (!named || !named->Rest.empty())
        return std::nullopt;
    return LogicMapPart{ named->Element,
                         hash != std::string_view::npos ? std::string(key.substr(hash + 1)) : std::string() };
}

std::optional<LogicGraphElement> FollowLogicGraphElement(const JsonValue& before, const JsonValue& now,
                                                         const LogicGraphElement& element)
{
    LogicGraphElement followed = element;
    if (IsLogicStateList(element.List))
    {
        const std::optional<LogicGraphElement> state =
            FollowLogicGraphElement(before, now, { .List = kStates, .Index = element.State });
        if (!state)
            return std::nullopt;
        followed.State = state->Index;
    }
    const std::optional<std::size_t> index =
        FollowListElement(KeysOfItsList(before, element), KeysOfItsList(now, followed), element.Index);
    if (!index)
        return std::nullopt;
    followed.Index = *index;
    return followed;
}
