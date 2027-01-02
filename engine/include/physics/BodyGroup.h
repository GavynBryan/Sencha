#pragma once

#include <physics/PhysicsTypes.h>

#include <cstddef>
#include <ranges>
#include <span>

// The dynamic bodies of one entity, which openings, relocation, fluid and gravity treat as one
// (docs/physics/rigid-bodies.md, "Groups"). A body in no group is a group of itself.
struct BodyGroup
{
    static constexpr std::size_t MaxBodies = 32;

    // Of the entity's PhysicsBodyLink. Where its centre of mass goes, the others go.
    PhysicsBodyId Leader{};
    // Of a group from PhysicsWorld::GroupOfBody: until a group is next made or a body of one removed.
    std::span<const PhysicsBodyId> Others{};
    // RigidBody::Buoyancy, for an entity without one.
    float Buoyancy = kDefaultBodyBuoyancy;

    [[nodiscard]] std::size_t Size() const { return 1 + Others.size(); }
    // The leader, then the others in the order they were given in.
    [[nodiscard]] auto Bodies() const
    {
        return std::views::iota(std::size_t{ 0 }, Size())
            | std::views::transform([leader = Leader, others = Others](std::size_t index) {
                  return index == 0 ? leader : others[index - 1];
              });
    }
};
