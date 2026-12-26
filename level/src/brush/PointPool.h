#pragma once

#include <math/Vec.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// Points welded within a tolerance: interning a point returns the index of the
// first one already within reach, or appends it. Linear, for the handful of
// points a section, a cut face or a carve outline mints. TVec is Vec2d or Vec3d.
template <typename TVec>
class PointPool
{
public:
    explicit PointPool(float tolerance) : Tolerance(tolerance) {}

    std::uint32_t Intern(const TVec& p)
    {
        if (const std::optional<std::uint32_t> found = Find(p))
            return *found;
        PointsList.push_back(p);
        return static_cast<std::uint32_t>(PointsList.size() - 1);
    }

    [[nodiscard]] std::optional<std::uint32_t> Find(const TVec& p) const
    {
        for (std::uint32_t i = 0; i < PointsList.size(); ++i)
            if (TVec::SqrDistance(PointsList[i], p) <= Tolerance * Tolerance)
                return i;
        return std::nullopt;
    }

    [[nodiscard]] const TVec& At(std::uint32_t i) const { return PointsList[i]; }
    [[nodiscard]] std::size_t Size() const { return PointsList.size(); }
    [[nodiscard]] std::span<const TVec> Points() const { return PointsList; }

private:
    float Tolerance;
    std::vector<TVec> PointsList;
};
