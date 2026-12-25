#include <core/containers/GraphWalk.h>

#include <core/containers/DependencyOrder.h>

#include <algorithm>

std::vector<bool> ReachableFrom(std::span<const std::size_t> starts, std::span<const std::vector<std::size_t>> next)
{
    std::vector<bool> reached(next.size(), false);
    std::vector<std::size_t> waiting(starts.begin(), starts.end());
    while (!waiting.empty())
    {
        const std::size_t node = waiting.back();
        waiting.pop_back();
        if (node >= next.size() || reached[node])
            continue;
        reached[node] = true;
        waiting.insert(waiting.end(), next[node].begin(), next[node].end());
    }
    return reached;
}

std::vector<std::size_t> FindLoop(std::span<const std::vector<std::size_t>> next)
{
    const std::vector<std::size_t> loopsAhead = OrderByDependencies(next).Unordered;
    if (loopsAhead.empty())
        return {};
    // Each of these leads to another of them, so following them comes round.
    std::vector<std::size_t> path{ loopsAhead.front() };
    while (true)
    {
        const std::size_t following = *std::ranges::find_if(next[path.back()], [&](std::size_t node) {
            return std::ranges::binary_search(loopsAhead, node);
        });
        if (const auto seen = std::ranges::find(path, following); seen != path.end())
            return { seen, path.end() };
        path.push_back(following);
    }
}
