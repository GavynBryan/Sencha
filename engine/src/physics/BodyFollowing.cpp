#include <physics/BodyFollowing.h>

#include <physics/components/RigidBody.h>
#include <world/SimulationTimeline.h>

bool IsFollowedHere(const World& world, EntityId entity, const RigidBody& body)
{
    return body.Motion == BodyMotion::Dynamic && !IsSimulatedHere(world, entity);
}

BodyMotion MotionHere(const World& world, EntityId entity, const RigidBody& body)
{
    return IsFollowedHere(world, entity, body) ? BodyMotion::Kinematic : body.Motion;
}
