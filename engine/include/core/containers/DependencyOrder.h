#pragma once

#include <cstddef>
#include <span>
#include <vector>

// Nodes 0 to n-1 in an order that puts each after every node it depends on,
// ties going to the lowest index, so nodes that depend on nothing keep the order
// they came in. A node in a cycle, or behind one, cannot be ordered: it is left
// out of Order and listed in Unordered, by index.
struct DependencyOrder
{
    std::vector<std::size_t> Order;
    std::vector<std::size_t> Unordered;
};

// `dependencies[i]` lists the nodes node i depends on; an index past the end
// names no node and is ignored. O((n + edges) log n).
[[nodiscard]] DependencyOrder OrderByDependencies(std::span<const std::vector<std::size_t>> dependencies);
