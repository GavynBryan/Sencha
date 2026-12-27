#include <physics/BodyFollowing.h>

#include <physics/components/RigidBody.h>
#include <world/SimulationTimeline.h>

bool IsDebris(const RigidBody& body)
{
    return body.Motion == BodyMotion::Dynamic && body.SimulatedBy == BodySimulator::EachMachine;
}

bool IsFollowedHere(const World& world, EntityId entity, const RigidBody& body)
{
    return body.Motion == BodyMotion::Dynamic && !IsDebris(body) && !IsSimulatedHere(world, entity);
}

BodyMotion MotionHere(const World& world, EntityId entity, const RigidBody& body)
{
    return IsFollowedHere(world, entity, body) ? BodyMotion::Kinematic : body.Motion;
}
