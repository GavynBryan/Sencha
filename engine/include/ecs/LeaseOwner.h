#pragma once

#include <ecs/EntityId.h>

#include <cstdint>

struct LeaseOwner
{
    EntityId      Entity;
    std::uint64_t Key = 0;

    [[nodiscard]] bool IsSet() const { return Entity.IsValid(); }
    friend bool operator==(const LeaseOwner&, const LeaseOwner&) = default;
};
