#include <core/containers/DependencyOrder.h>

#include <functional>
#include <queue>

DependencyOrder OrderByDependencies(std::span<const std::vector<std::size_t>> dependencies)
{
    const std::size_t count = dependencies.size();
    std::vector<std::size_t> waitingOn(count, 0);
    std::vector<std::vector<std::size_t>> dependents(count);
    for (std::size_t node = 0; node < count; ++node)
        for (const std::size_t dependency : dependencies[node])
            if (dependency < count)
            {
                ++waitingOn[node];
                dependents[dependency].push_back(node);
            }

    std::priority_queue<std::size_t, std::vector<std::size_t>, std::greater<>> ready;
    for (std::size_t node = 0; node < count; ++node)
        if (waitingOn[node] == 0)
            ready.push(node);

    DependencyOrder result;
    result.Order.reserve(count);
    while (!ready.empty())
    {
        const std::size_t node = ready.top();
        ready.pop();
        result.Order.push_back(node);
        for (const std::size_t dependent : dependents[node])
            if (--waitingOn[dependent] == 0)
                ready.push(dependent);
    }
    for (std::size_t node = 0; node < count; ++node)
        if (waitingOn[node] != 0)
            result.Unordered.push_back(node);
    return result;
}
