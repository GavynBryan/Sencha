#pragma once

#include <navigation/NavAgent.h>

class World;

struct NavDestination
{
    NavDestinationKind Kind = NavDestinationKind::Point;
    Vec3d Point = Vec3d::Zero();
    EntityId Target;
    bool Follow = false;
    float ArriveRadius = 0.0f;
    float SpeedScale = 1.0f;

    [[nodiscard]] static NavDestination AtPoint(const Vec3d& point)
    {
        NavDestination destination;
        destination.Point = point;
        return destination;
    }

    [[nodiscard]] static NavDestination AtEntity(EntityId target, bool follow = false)
    {
        NavDestination destination;
        destination.Kind = NavDestinationKind::Entity;
        destination.Target = target;
        destination.Follow = follow;
        return destination;
    }
};

// Replaces the agent's current order with a new one and returns its id; an
// invalid id when `agent` is not a live NavAgent. Nothing else gives an order.
NavRequestId RequestNavigation(World& world, EntityId agent, const NavDestination& destination);
// Ends the current order. Progress reports Cancelled under the returned id.
NavRequestId CancelNavigation(World& world, EntityId agent);

enum class NavRequestStanding : std::uint8_t
{
    Current,
    // Another order replaced it; its outcome will never be reported.
    Superseded,
    NoAgent,
};

// The phase of an order that ended by itself.
[[nodiscard]] NavAgentPhase EndedPhase(NavAgentFailure failure);

struct NavRequestState
{
    NavRequestStanding Standing = NavRequestStanding::NoAgent;
    NavAgentPhase Phase = NavAgentPhase::Idle;
    NavAgentFailure Failure = NavAgentFailure::None;
};

// What became of `request`. An order the follower has not taken up yet reads
// as Planning, or Cancelled for a cancel.
[[nodiscard]] NavRequestState ReadNavigation(const World& world, EntityId agent, NavRequestId request);
// What became of the agent's order, whichever it is.
[[nodiscard]] NavRequestState ReadLatestNavigation(const World& world, EntityId agent);

// Whether `progress` is about `order`. A loaded order has no id until the follower takes it up.
[[nodiscard]] bool IsTakenUp(const NavAgentRequest& order, const NavAgentProgress& progress);
// The id after every one the agent has had.
[[nodiscard]] NavRequestId NextOrderId(const NavAgentRequest& order, const NavAgentProgress& progress);
