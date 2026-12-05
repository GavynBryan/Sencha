#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>

using EntityIndex = uint32_t;
constexpr EntityIndex InvalidEntityIndex = UINT32_MAX;

// Generational handle; storage indexes by Index and APIs validate Generation.
struct EntityId
{
    EntityIndex Index      = InvalidEntityIndex;
    uint32_t    Generation = 0;

    bool IsValid() const { return Index != InvalidEntityIndex; }
    bool operator==(const EntityId&) const = default;
    auto operator<=>(const EntityId&) const = default;
};

struct EntityIdHash
{
    [[nodiscard]] std::size_t operator()(EntityId entity) const noexcept
    {
        std::uint64_t x = (static_cast<std::uint64_t>(entity.Index) << 32)
                        | static_cast<std::uint64_t>(entity.Generation);
        x ^= x >> 30;
        x *= 0xbf58476d1ce4e5b9ULL;
        x ^= x >> 27;
        x *= 0x94d049bb133111ebULL;
        x ^= x >> 31;
        return static_cast<std::size_t>(x);
    }
};
