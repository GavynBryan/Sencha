#pragma once

// Internal Jolt-side header. The pairs of bodies told to pass through each other
// (docs/physics/rigid-bodies.md, "Pairs that pass through each other").

#include <Jolt/Jolt.h>

#include <Jolt/Core/Reference.h>
#include <Jolt/Physics/Collision/CollisionGroup.h>
#include <Jolt/Physics/Collision/GroupFilter.h>

#include <physics/PhysicsTypes.h>

#include <vector>

namespace JPH
{
class PhysicsSystem;
}

// Every group filter in the world is one of these. A body has its own only while it
// is excluded from another, so an excluded pair always has two.
class BodyPairFilter final : public JPH::GroupFilter
{
public:
    explicit BodyPairFilter(PhysicsBodyId body);

    bool CanCollide(const JPH::CollisionGroup& group, const JPH::CollisionGroup& other) const override;

    [[nodiscard]] PhysicsBodyId Body() const { return Owner; }
    [[nodiscard]] const std::vector<PhysicsBodyId>& Excluded() const { return Others; }
    [[nodiscard]] bool Excludes(PhysicsBodyId other) const;
    void Exclude(PhysicsBodyId other);
    void Include(PhysicsBodyId other);

private:
    PhysicsBodyId Owner;
    std::vector<PhysicsBodyId> Others; // sorted by id
};

class BodyPairExclusions
{
public:
    explicit BodyPairExclusions(const JPH::PhysicsSystem& system);

    // True when the pair was not already as asked. False too for one body given twice
    // and for a body that is not in the world.
    bool Exclude(PhysicsBodyId a, PhysicsBodyId b);
    bool Include(PhysicsBodyId a, PhysicsBodyId b);
    [[nodiscard]] bool Excludes(PhysicsBodyId a, PhysicsBodyId b) const;
    // Before the body is destroyed, so that no later body with its id inherits a pair.
    void Forget(PhysicsBodyId body);

private:
    [[nodiscard]] BodyPairFilter* FilterOf(PhysicsBodyId body) const;
    BodyPairFilter& FilterFor(PhysicsBodyId body);
    void RemoveFrom(PhysicsBodyId body, PhysicsBodyId other);
    void Install(PhysicsBodyId body, const BodyPairFilter* filter);

    const JPH::PhysicsSystem& System;
    std::vector<JPH::Ref<BodyPairFilter>> Filters; // by body index
};
