#pragma once

#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>
#include <gameplay_tags/GameplayTagId.h>

#include <cstdint>
#include <vector>

class GameplayTagRegistry;
class World;

// Places a group's members can hold in a claim with a capacity: a role only so
// many may take, a token only so many may spend, a signal. A holder is a
// LeaseOwner, so an ability that holds a claim through claims.hold lets go when
// it ends. Whoever takes a place without the verb gives it back.
// docs/gameplay/claims.md.
class ClaimBoard
{
public:
    // Takes a place in `claim` within `group` for `holder`: true when it holds
    // one now, already did, or one of `capacity` was free.
    bool Take(GameplayTagId group, GameplayTagId claim, const LeaseOwner& holder, std::uint32_t capacity);
    // Whether Take would answer true.
    [[nodiscard]] bool CanTake(GameplayTagId group, GameplayTagId claim, const LeaseOwner& holder,
                               std::uint32_t capacity) const;
    // Take, letting go of every other place `holder` has; it keeps those when there is none to take.
    bool MoveTo(GameplayTagId group, GameplayTagId claim, const LeaseOwner& holder, std::uint32_t capacity);
    void Release(GameplayTagId group, GameplayTagId claim, const LeaseOwner& holder);
    void ReleaseAll(const LeaseOwner& holder);

    [[nodiscard]] std::uint32_t Count(GameplayTagId group, GameplayTagId claim) const;
    // Whether any of `entity`'s leases holds a place.
    [[nodiscard]] bool Holds(GameplayTagId group, GameplayTagId claim, EntityId entity) const;

private:
    struct Place
    {
        GameplayTagId Group;
        GameplayTagId Claim;
        LeaseOwner Holder;

        bool operator==(const Place&) const = default;
    };

    std::vector<Place> Places;
};

// Live entities whose tags hold `group` or a tag beneath it.
[[nodiscard]] std::uint32_t CountGroupMembers(const World& world, GameplayTagId group,
                                              const GameplayTagRegistry& tags);

// A claim's capacity in a group of `members`: `count`, or `share` of the
// members rounded down if that is more.
[[nodiscard]] std::uint32_t ClaimCapacity(std::uint32_t count, float share, std::uint32_t members);
