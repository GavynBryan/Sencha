#include "LogicGraphPaths.h"

#include <algorithm>
#include <format>

std::vector<std::uint16_t> LogicListPlaces(const CompiledLogicSteps& table, std::uint16_t frame,
                                           std::uint16_t instance)
{
    std::vector<std::uint16_t> places;
    for (; frame != 0; frame = table.Frames[frame].Outer)
    {
        const std::uint16_t copies = table.Frames[frame].Copies;
        places.push_back(static_cast<std::uint16_t>(instance % copies));
        instance = static_cast<std::uint16_t>(instance / copies);
    }
    std::ranges::reverse(places);
    return places;
}

std::string LogicListPlacesText(const CompiledLogicSteps& table, std::uint16_t frame, std::uint16_t instance)
{
    std::string text;
    for (const std::uint16_t place : LogicListPlaces(table, frame, instance))
        text += std::format(" #{}", place + 1);
    return text;
}

std::optional<std::uint16_t> LogicInstanceAt(const CompiledLogicSteps& table, std::uint16_t frame,
                                             std::span<const std::uint16_t> at)
{
    std::uint32_t instance = 0;
    std::uint32_t copies = 1;
    for (; frame != 0; frame = table.Frames[frame].Outer)
    {
        if (at.empty() || at.back() >= table.Frames[frame].Copies)
            return std::nullopt;
        instance += at.back() * copies;
        copies *= table.Frames[frame].Copies;
        at = at.first(at.size() - 1);
    }
    return at.empty() ? std::optional(static_cast<std::uint16_t>(instance)) : std::nullopt;
}

std::uint16_t FindLogicStepAt(const CompiledLogicSteps& table, std::string_view key)
{
    const auto found = std::ranges::find(table.Steps, key, &CompiledLogicStep::Key);
    return found != table.Steps.end() && found->Body != nullptr
        ? static_cast<std::uint16_t>(found - table.Steps.begin())
        : kNoLogicStep;
}
