#pragma once

#include <cstddef>
#include <span>
#include <vector>

// Walks over nodes 0 to n-1, where `next[i]` lists the nodes node i leads to. An
// index past the end names no node and is ignored.

// One flag for each node: whether a walk from any of `starts` comes to it.
[[nodiscard]] std::vector<bool> ReachableFrom(std::span<const std::size_t> starts,
                                              std::span<const std::vector<std::size_t>> next);

// The nodes of one loop, each leading to the one after it and the last to the first; empty when no
// walk can come back to where it was.
[[nodiscard]] std::vector<std::size_t> FindLoop(std::span<const std::vector<std::size_t>> next);
