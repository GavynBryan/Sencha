#include "logic/LogicGraphKeys.h"

#include "data/DataPath.h"
#include "data/JsonObjectEdit.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <span>

namespace
{
constexpr std::string_view kStates = "states";
constexpr std::array<std::string_view, 4> kOwnLists = { kStates, "slots", "variables", "parameters" };
constexpr std::array<std::string_view, 3> kStateLists = { kLogicFlowSteps, kLogicStateHolds, kLogicStateExits };

// Takes ".<list>" off the front of `rest`, for one of `lists`; empty when it begins with none of them.
std::string_view TakeList(std::string_view& rest, std::span<const std::string_view> lists)
{
    if (!rest.starts_with('.'))
        return {};
    const std::string_view name = rest.substr(1, rest.find_first_of(".[{", 1) - 1);
    const auto list = std::ranges::find(lists, name);
    if (list == lists.end())
        return {};
    rest.remove_prefix(1 + name.size());
    return *list;
}

// Where the element with `key` is in `list`, one of `state`'s where it is one.
std::optional<std::size_t> PlaceOf(const JsonValue& data, const LogicGraphListKey& list, std::string_view key)
{
    LogicGraphElement element{ .List = list.List, .State = list.State };
    for (; const JsonValue* each = FindLogicGraphElement(data, element); ++element.Index)
        if (ReadMemberString(*each, "key") == key)
            return element.Index;
    return std::nullopt;
}

// Takes "[<index>]" or "{<key>}" off the front of `rest`, and answers where in `list` that is.
std::optional<std::size_t> TakePlace(std::string_view& rest, const JsonValue& data, const LogicGraphListKey& list)
{
    const bool keyed = rest.starts_with('{');
    const std::size_t close = rest.find(keyed ? '}' : ']');
    if ((!keyed && !rest.starts_with('[')) || close == std::string_view::npos)
        return std::nullopt;
    const std::string_view named = rest.substr(1, close - 1);
    std::optional<std::size_t> place;
    if (keyed)
        place = PlaceOf(data, list, named);
    else if (std::size_t index = 0;
             std::from_chars(named.data(), named.data() + named.size(), index).ptr == named.data() + named.size())
        place = index;
    if (place)
        rest.remove_prefix(close + 1);
    return place;
}

// A list, with the state it is of taken first; `rest` is then what follows it.
std::optional<LogicGraphListKey> TakeWholeList(const JsonValue& data, std::string_view& rest)
{
    if (!rest.starts_with(kDataPathRoot))
        return std::nullopt;
    rest.remove_prefix(kDataPathRoot.size());
    LogicGraphListKey found{ .List = TakeList(rest, kOwnLists) };
    if (found.List.empty())
        return std::nullopt;
    if (found.List != kStates)
        return found;
    std::string_view within = rest;
    const std::optional<std::size_t> state = TakePlace(within, data, found);
    const std::string_view own = state ? TakeList(within, kStateLists) : std::string_view();
    if (own.empty())
        return found;
    rest = within;
    return LogicGraphListKey{ .List = own, .State = *state };
}
} // namespace

std::optional<LogicGraphListKey> ParseLogicGraphListKey(const JsonValue& data, std::string_view key)
{
    const std::optional<LogicGraphListKey> list = TakeWholeList(data, key);
    return key.empty() ? list : std::nullopt;
}

std::optional<LogicGraphKey> ParseLogicGraphKey(const JsonValue& data, std::string_view key)
{
    const std::optional<LogicGraphListKey> list = TakeWholeList(data, key);
    const std::optional<std::size_t> index = list ? TakePlace(key, data, *list) : std::nullopt;
    if (!index || FindLogicGraphElement(data, { list->List, *index, list->State }) == nullptr
        || (!key.empty() && !key.starts_with('.')))
        return std::nullopt;
    if (!key.empty())
        key.remove_prefix(1);
    return LogicGraphKey{ .Element = { .List = list->List, .Index = *index, .State = list->State }, .Rest = key };
}

std::string LogicGraphElementPath(const LogicGraphElement& element)
{
    return IsLogicStateList(element.List)
        ? std::format("{}.{}[{}].{}[{}]", kDataPathRoot, kStates, element.State, element.List, element.Index)
        : std::format("{}.{}[{}]", kDataPathRoot, element.List, element.Index);
}

std::string LogicGraphElementPathByKey(const JsonValue& data, const LogicGraphElement& element)
{
    const auto named = [&](const LogicGraphElement& each) {
        const JsonValue* found = FindLogicGraphElement(data, each);
        return std::format(".{}{{{}}}", each.List, found != nullptr ? ReadMemberString(*found, "key") : std::string());
    };
    const std::string state =
        IsLogicStateList(element.List) ? named({ .List = kStates, .Index = element.State }) : std::string();
    return std::format("{}{}{}", kDataPathRoot, state, named(element));
}
