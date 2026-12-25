#pragma once

#include <core/hash/Fnv1a.h>
#include <core/hash/SplitMix64.h>
#include <ecs/LeaseOwner.h>

#include <cstdint>
#include <string_view>

// The keys one holder numbers its leases with, apart from those of every other
// holder on the same entity.
class LeaseKeys
{
public:
    static constexpr std::uint64_t kCount = 0x10000;

    // `kind` says what holds them, since two kinds may go by one identity.
    LeaseKeys(EntityId entity, std::string_view kind, std::uint64_t identity)
        : Entity_(entity)
    {
        std::uint64_t hash = kFnv1aOffsetBasis;
        HashFnv1aBytes(hash, kind.data(), kind.size());
        HashFnv1aValue(hash, identity);
        First_ = SplitMix64(hash) & ~(kCount - 1);
    }

    [[nodiscard]] EntityId Entity() const { return Entity_; }
    [[nodiscard]] std::uint64_t First() const { return First_; }
    [[nodiscard]] std::uint64_t Last() const { return First_ + kCount - 1; }

    [[nodiscard]] LeaseOwner Owner(std::uint16_t number) const { return { .Entity = Entity_, .Key = First_ + number }; }
    [[nodiscard]] std::uint16_t NumberOf(const LeaseOwner& owner) const
    {
        return static_cast<std::uint16_t>(owner.Key - First_);
    }

private:
    EntityId Entity_;
    std::uint64_t First_ = 0;
};
