#include <logic/steps/LogicLimits.h>

#include <format>

bool CheckLogicLimits(std::span<const LogicLimit> limits, std::vector<std::string>& errors)
{
    const std::size_t before = errors.size();
    for (const LogicLimit& limit : limits)
        if (limit.Has > limit.Most)
            errors.push_back(std::format("{} {}; a graph has at most {}", limit.Has, limit.What, limit.Most));
    return errors.size() == before;
}
