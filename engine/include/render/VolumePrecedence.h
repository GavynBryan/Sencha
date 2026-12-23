#pragma once

#include <cstdint>

// Which of the volumes that hold a point it takes: the one of higher priority, then the smaller, then the
// one of lower index.
struct VolumePrecedence
{
    std::int32_t Priority = 0;
    float CubicMetres = 0.0f;
    std::uint32_t StableIndex = 0;

    [[nodiscard]] constexpr bool GoesBefore(const VolumePrecedence& other) const
    {
        if (Priority != other.Priority)
            return Priority > other.Priority;
        if (CubicMetres != other.CubicMetres)
            return CubicMetres < other.CubicMetres;
        return StableIndex < other.StableIndex;
    }
};
