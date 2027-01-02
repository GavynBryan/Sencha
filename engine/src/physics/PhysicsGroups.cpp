// PhysicsWorld's groups: how one is checked and made, and put elsewhere.

#include <physics/PhysicsWorld.h>

#include "GroupFormation.h"
#include "PhysicsWorldImpl.h"

#include <algorithm>
#include <cassert>

namespace
{
bool MayBeGrouped(const PhysicsWorldImpl& impl, const BodyGroup& group)
{
    const JPH::Body* const leader = BodyOf(impl, group.Leader);
    return leader != nullptr && std::ranges::all_of(group.Bodies(), [&](PhysicsBodyId id) {
        const JPH::Body* const body = BodyOf(impl, id);
        return body != nullptr && body->IsDynamic() && body->GetUserData() == leader->GetUserData()
            && !impl.Groups.IsInOne(id) && std::ranges::count(group.Bodies(), id) == 1;
    });
}
} // namespace

bool PhysicsWorld::GroupBodies(const BodyGroup& group)
{
    if (group.Size() > BodyGroup::MaxBodies)
    {
        ++Impl->CapacityFailures.GroupsRefused;
        return false;
    }
    const bool mayBe = MayBeGrouped(*Impl, group);
    assert(mayBe && "A group needs different live dynamic bodies of one entity, none of them in a group "
                    "(docs/physics/rigid-bodies.md, \"Groups\")");
    if (mayBe)
        Impl->Groups.Add(group);
    return mayBe;
}

BodyGroup PhysicsWorld::GroupOfBody(PhysicsBodyId id) const
{
    return Impl->Groups.Of(id);
}

std::size_t PhysicsWorld::BodyGroupCount() const
{
    return Impl->Groups.Count();
}

BodyGroup PhysicsWorld::BodyGroupAt(std::size_t index) const
{
    return Impl->Groups.At(index);
}

void PhysicsWorld::TeleportGroup(PhysicsBodyId leader, const BodyTransform& pose, const Vec3d& linearVelocity,
                                 const Vec3d& angularVelocity)
{
    const GroupFormation formation(*this, leader);
    TeleportBody(leader, pose.Position, pose.Rotation);
    if (const JPH::Body* const body = BodyOf(*Impl, leader); body != nullptr && body->IsDynamic())
    {
        SetLinearVelocity(leader, linearVelocity);
        SetAngularVelocity(leader, angularVelocity);
    }
    formation.GoTo(*this);
}
