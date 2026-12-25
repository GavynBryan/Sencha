#include "map/LogicMapKeys.h"

#include "logic/LogicGraphKeys.h"

#include <format>

std::string LogicMapKey(const LogicGraphElement& element, std::string_view outlet)
{
    const std::string path = LogicGraphElementPath(element);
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
