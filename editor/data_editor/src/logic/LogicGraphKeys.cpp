#include "logic/LogicGraphKeys.h"

#include "data/DataPath.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>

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
    const std::string_view name = rest.substr(1, rest.find_first_of(".[", 1) - 1);
    const auto list = std::ranges::find(lists, name);
    if (list == lists.end())
        return {};
    rest.remove_prefix(1 + name.size());
    return *list;
}

// Takes "[<index>]" off the front of `rest`.
std::optional<std::size_t> TakeIndex(std::string_view& rest)
{
    const std::size_t close = rest.find(']');
    std::size_t index = 0;
    if (!rest.starts_with('[') || close == std::string_view::npos
        || std::from_chars(rest.data() + 1, rest.data() + close, index).ptr != rest.data() + close)
        return std::nullopt;
    rest.remove_prefix(close + 1);
    return index;
}

// A list, with the state it is of taken first; `rest` is then what follows it.
std::optional<LogicGraphListKey> TakeWholeList(std::string_view& rest)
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
    const std::optional<std::size_t> state = TakeIndex(within);
    const std::string_view own = state ? TakeList(within, kStateLists) : std::string_view();
    if (own.empty())
        return found;
    rest = within;
    return LogicGraphListKey{ .List = own, .State = *state };
}
} // namespace

std::optional<LogicGraphListKey> ParseLogicGraphListKey(std::string_view key)
{
    const std::optional<LogicGraphListKey> list = TakeWholeList(key);
    return key.empty() ? list : std::nullopt;
}

std::optional<LogicGraphKey> ParseLogicGraphKey(std::string_view key)
{
    const std::optional<LogicGraphListKey> list = TakeWholeList(key);
    const std::optional<std::size_t> index = list ? TakeIndex(key) : std::nullopt;
    if (!index || (!key.empty() && !key.starts_with('.')))
        return std::nullopt;
    if (!key.empty())
        key.remove_prefix(1);
    return LogicGraphKey{ .Element = { .List = list->List, .Index = *index, .State = list->State }, .Rest = key };
}

std::string LogicGraphElementKey(const LogicGraphElement& element)
{
    return IsLogicStateList(element.List)
        ? std::format("{}.{}[{}].{}[{}]", kDataPathRoot, kStates, element.State, element.List, element.Index)
        : std::format("{}.{}[{}]", kDataPathRoot, element.List, element.Index);
}
