#pragma once

#include <core/hash/Fnv1a.h>
#include <math/Vec.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

// Points in a uniform hash grid of cubic cells, for finding the points near a
// position or along a segment without comparing every pair. Shared by the
// brush weld and the cook's T-junction pass.

class PointGrid
{
public:
    explicit PointGrid(float cell) : Cell(cell) {}

    void Add(std::uint32_t point, const Vec3d& position) { Cells[KeyOf(position)].push_back(point); }

    // Every point in the cells meeting the box [min, max].
    template <typename Visit>
    void ForBox(const Vec3d& min, const Vec3d& max, Visit&& visit) const
    {
        const CellKey lo = KeyOf(min);
        const CellKey hi = KeyOf(max);
        for (std::int64_t x = lo.X; x <= hi.X; ++x)
            for (std::int64_t y = lo.Y; y <= hi.Y; ++y)
                for (std::int64_t z = lo.Z; z <= hi.Z; ++z)
                    if (const auto found = Cells.find(CellKey{ x, y, z }); found != Cells.end())
                        for (const std::uint32_t point : found->second)
                            visit(point);
    }

    template <typename Visit>
    void ForNear(const Vec3d& position, float radius, Visit&& visit) const
    {
        const Vec3d r{ radius, radius, radius };
        ForBox(position - r, position + r, visit);
    }

    // Every point in the cells within `radius` of the segment ab, walked in
    // steps no longer than a cell on any axis, so each step's box meets at
    // most two cells per axis. A point may be visited more than once.
    template <typename Visit>
    void ForAlong(const Vec3d& a, const Vec3d& b, float radius, Visit&& visit) const
    {
        const Vec3d d = b - a;
        const float longest = std::max({ std::abs(d.X), std::abs(d.Y), std::abs(d.Z) });
        const int steps = std::max(1, static_cast<int>(std::ceil(longest / Cell)));
        Vec3d from = a;
        for (int s = 1; s <= steps; ++s)
        {
            const Vec3d to = s == steps ? b : a + d * (static_cast<float>(s) / static_cast<float>(steps));
            const Vec3d min{ std::min(from.X, to.X) - radius, std::min(from.Y, to.Y) - radius,
                             std::min(from.Z, to.Z) - radius };
            const Vec3d max{ std::max(from.X, to.X) + radius, std::max(from.Y, to.Y) + radius,
                             std::max(from.Z, to.Z) + radius };
            ForBox(min, max, visit);
            from = to;
        }
    }

private:
    struct CellKey
    {
        std::int64_t X = 0;
        std::int64_t Y = 0;
        std::int64_t Z = 0;
        bool operator==(const CellKey&) const = default;
    };

    struct CellKeyHash
    {
        std::size_t operator()(const CellKey& key) const
        {
            std::uint64_t hash = kFnv1aOffsetBasis;
            HashFnv1aValue(hash, key.X);
            HashFnv1aValue(hash, key.Y);
            HashFnv1aValue(hash, key.Z);
            return static_cast<std::size_t>(hash);
        }
    };

    CellKey KeyOf(const Vec3d& p) const
    {
        return CellKey{ static_cast<std::int64_t>(std::floor(p.X / Cell)),
                        static_cast<std::int64_t>(std::floor(p.Y / Cell)),
                        static_cast<std::int64_t>(std::floor(p.Z / Cell)) };
    }

    float Cell;
    std::unordered_map<CellKey, std::vector<std::uint32_t>, CellKeyHash> Cells;
};
