#include <logic/graph/LogicKeyPath.h>

#include <format>

std::string LogicKeyPath(std::string_view state, std::string_view list, std::string_view key)
{
    return state.empty() ? std::format("$.data.{}{{{}}}", list, key)
                         : std::format("$.data.states{{{}}}.{}{{{}}}", state, list, key);
}
