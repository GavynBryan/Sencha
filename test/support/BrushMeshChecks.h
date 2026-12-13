#pragma once

#include "brush/BrushMesh.h"

#include <cstdint>
#include <unordered_map>

// Every undirected edge is shared by exactly two faces that traverse it in
// opposite directions: closed, and consistently wound.
inline bool IsConsistentlyWound(const BrushMesh& mesh)
{
    std::unordered_map<std::uint64_t, int> net;   // +1/-1 per traversal, must cancel
    std::unordered_map<std::uint64_t, int> count; // must be 2
    for (const BrushFace& face : mesh.Faces)
    {
        const std::size_t n = face.Loop.size();
        for (std::size_t i = 0; i < n; ++i)
        {
            const std::uint32_t a = face.Loop[i];
            const std::uint32_t b = face.Loop[(i + 1) % n];
            const std::uint64_t key = a < b ? (static_cast<std::uint64_t>(a) << 32) | b
                                            : (static_cast<std::uint64_t>(b) << 32) | a;
            net[key] += a < b ? 1 : -1;
            count[key] += 1;
        }
    }
    for (const auto& [key, c] : count)
        if (c != 2)
            return false;
    for (const auto& [key, n] : net)
        if (n != 0)
            return false;
    return true;
}
