#pragma once

#include <cstdint>

// Whether a count that wraps has gone on from `b` to `a`. One gone by more than half its range reads as gone back.
[[nodiscard]] constexpr bool AbilityCountAfter(std::uint16_t a, std::uint16_t b)
{
    return a != b && static_cast<std::uint16_t>(a - b) < 0x8000;
}
