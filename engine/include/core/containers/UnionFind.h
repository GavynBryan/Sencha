#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <vector>

// Disjoint sets of the indices below `count`. A set is named by its lowest member.
class UnionFind
{
public:
    explicit UnionFind(std::size_t count) : Parent(count) { std::iota(Parent.begin(), Parent.end(), 0u); }

    [[nodiscard]] std::uint32_t Find(std::uint32_t i)
    {
        while (Parent[i] != i)
            i = Parent[i] = Parent[Parent[i]];
        return i;
    }

    void Join(std::uint32_t a, std::uint32_t b)
    {
        a = Find(a);
        b = Find(b);
        Parent[std::max(a, b)] = std::min(a, b);
    }

private:
    std::vector<std::uint32_t> Parent;
};
