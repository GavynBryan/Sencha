#pragma once

// Internal Jolt-side header. Which pairs of bodies the step looks for contacts between,
// past their layers: by channel, pairs told to pass through each other, and bodies that meet
// a local collision set in place of the level (docs/physics/rigid-bodies.md).

#include <Jolt/Jolt.h>

#include <Jolt/Core/Reference.h>
#include <Jolt/Physics/Collision/CollisionGroup.h>
#include <Jolt/Physics/Collision/GroupFilter.h>

#include <math/geometry/3d/Plane.h>
#include <physics/PhysicsTypes.h>

#include <cstddef>
#include <optional>
#include <vector>

namespace JPH
{
class Body;
class PhysicsSystem;
}

// Whether `point` is behind the plane of an opening, and not at it.
[[nodiscard]] bool IsBehindOpening(const Plane& opening, const Vec3d& point);

// Two things that move, of which one stands in an opening.
[[nodiscard]] bool IsMovingAtAnOpening(const JPH::Body& body1, const JPH::Body& body2);

// Every body's channels are the two ids of its group, whether or not it has a filter.
[[nodiscard]] inline JPH::CollisionGroup GroupOf(CollisionFilter collision)
{
    return JPH::CollisionGroup(nullptr, collision.Is, collision.Meets);
}

[[nodiscard]] inline CollisionFilter CollisionOf(const JPH::CollisionGroup& group)
{
    return CollisionFilter{ .Is = group.GetGroupID(), .Meets = group.GetSubGroupID() };
}

// Every group filter in the world is one of these. A body has its own only while it has
// something to say, so most have none. Two without one are not asked their channels:
// kLayerDefaults (PhysicsLayers.h) is checked to meet wherever the layers pair.
class BodyPairFilter final : public JPH::GroupFilter
{
public:
    explicit BodyPairFilter(PhysicsBodyId body);

    bool CanCollide(const JPH::CollisionGroup& group, const JPH::CollisionGroup& other) const override;

    [[nodiscard]] PhysicsBodyId Body() const { return Owner; }
    struct Exclusion
    {
        PhysicsBodyId Other;
        uint8_t By = 0; // PairExclusion bits
    };

    [[nodiscard]] const std::vector<Exclusion>& Excluded() const { return Others; }
    [[nodiscard]] bool Excludes(PhysicsBodyId other) const;
    // True when the pair now meets differently.
    bool Exclude(PhysicsBodyId other, PairExclusion by);
    bool Include(PhysicsBodyId other, PairExclusion by);
    void Forget(PhysicsBodyId other);

    [[nodiscard]] bool SaysNothing() const;

    StaticCollisionSource StaticCollision{};
    bool IsLocalSet = false;
    std::optional<Plane> Opening{}; // of a local collision set: BodyDesc::Opening
    bool HasOwnChannels = false;

private:
    [[nodiscard]] std::vector<Exclusion>::iterator Find(PhysicsBodyId other);

    PhysicsBodyId Owner;
    std::vector<Exclusion> Others; // sorted by id
};

class BodyPairFilters
{
public:
    explicit BodyPairFilters(JPH::PhysicsSystem& system);

    // True when the pair now meets differently. False too for one body given twice
    // and for a body that is not in the world.
    bool Exclude(PhysicsBodyId a, PhysicsBodyId b, PairExclusion by);
    bool Include(PhysicsBodyId a, PhysicsBodyId b, PairExclusion by);
    [[nodiscard]] bool Excludes(PhysicsBodyId a, PhysicsBodyId b) const;

    // True when the source changed. False too for a body that does not move or is not in the world.
    bool SetStaticCollision(PhysicsBodyId body, StaticCollisionSource source);
    [[nodiscard]] StaticCollisionSource StaticCollisionOf(PhysicsBodyId body) const;
    // True when the channels changed. False too for a body that is not in the world.
    bool SetChannels(PhysicsBodyId body, CollisionFilter channels);
    // To be told of every body in the world once it is made, so that one off its kind's default has a filter.
    void NoteChannels(PhysicsBodyId body);
    [[nodiscard]] std::size_t Count() const;
    // `body` is a local collision set, met by the bodies that name it and no other.
    void AddLocalSet(PhysicsBodyId body, const std::optional<Plane>& opening);
    // The plane of the opening `body` stands in, by the set it names: what is behind that plane is past the link and
    // not beside it. None when it names no set with an opening, or when `other` names the same set.
    [[nodiscard]] const Plane* OpeningReachedThrough(PhysicsBodyId body, StaticCollisionSource other) const;
    // Whether two that move, one of them at an opening, are on two sides of its link at `point`: what
    // reaches behind an opening is on the far side, not in the place it is held in.
    [[nodiscard]] bool AreApartAt(PhysicsBodyId a, PhysicsBodyId b, const Vec3d& point) const;

    // The bodies whose set it is; none unless `set` is a local collision set.
    [[nodiscard]] std::vector<PhysicsBodyId> BodiesNaming(PhysicsBodyId set) const;
    // Before the body is destroyed, so that no later body with its id inherits a rule. Bodies that named it as
    // their set meet no static geometry from now on.
    void Forget(PhysicsBodyId body);

private:
    [[nodiscard]] BodyPairFilter* FilterOf(PhysicsBodyId body) const;
    BodyPairFilter& FilterFor(PhysicsBodyId body);
    void DropIfSilent(PhysicsBodyId body);
    void Install(PhysicsBodyId body, const BodyPairFilter* filter);

    JPH::PhysicsSystem& System;
    std::vector<JPH::Ref<BodyPairFilter>> Filters; // by body index
};
