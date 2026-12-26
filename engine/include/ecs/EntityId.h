#pragma once

#include <core/hash/SplitMix64.h>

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

inline uint64_t PackEntity(EntityId entity)
{
    return (static_cast<uint64_t>(entity.Generation) << 32)
        | static_cast<uint64_t>(entity.Index);
}

// No entity has generation 0, so 0 unpacks to none.
inline EntityId UnpackEntity(uint64_t value)
{
    const auto generation = static_cast<uint32_t>(value >> 32);
    return generation == 0 ? EntityId{} : EntityId{ static_cast<uint32_t>(value & 0xffffffffu), generation };
}

struct EntityIdHash
{
    [[nodiscard]] std::size_t operator()(EntityId entity) const noexcept
    {
        std::uint64_t state = PackEntity(entity);
        return static_cast<std::size_t>(SplitMix64(state));
    }
};
