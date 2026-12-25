#include <navigation/NavAgentRequests.h>

#include <ecs/ComponentTypeId.h>
#include <ecs/World.h>
#include <math/FiniteOr.h>
#include <world/identity/PendingReferences.h>

#include <algorithm>
#include <utility>

namespace
{
    NavRequestId IssueOrder(World& world, EntityId agent, NavAgentRequest order)
    {
        const NavAgentProgress* progress = std::as_const(world).TryGetIfRegistered<NavAgentProgress>(agent);
        NavAgentRequest* current = progress != nullptr ? world.TryGet<NavAgentRequest>(agent) : nullptr;
        if (current == nullptr)
            return {};
        order.Id = NextOrderId(*current, *progress);
        *current = order;
        ForgetPendingReferences(world, agent, ResolveComponentTypeId<NavAgentRequest>());
        return order.Id;
    }
}

bool IsTakenUp(const NavAgentRequest& order, const NavAgentProgress& progress)
{
    return order.Id == progress.Request && (order.Id.IsValid() || order.Kind == NavDestinationKind::None);
}

NavRequestId NextOrderId(const NavAgentRequest& order, const NavAgentProgress& progress)
{
    const std::uint32_t next = (order.Id.IsValid() ? order.Id : progress.Request).Value + 1;
    return NavRequestId{ next != 0 ? next : 1 };
}

NavRequestId RequestNavigation(World& world, EntityId agent, const NavDestination& destination)
{
    NavAgentRequest order;
    order.Kind = destination.Kind;
    order.Point = destination.Point;
    order.Target = destination.Kind == NavDestinationKind::Entity ? destination.Target : EntityId{};
    order.Follow = destination.Kind == NavDestinationKind::Entity && destination.Follow;
    order.ArriveRadius = std::max(0.0f, FiniteOr(destination.ArriveRadius, 0.0f));
    const float speed = FiniteOr(destination.SpeedScale, 1.0f);
    order.SpeedScale = speed > 0.0f ? std::min(speed, 1.0f) : 1.0f;
    return IssueOrder(world, agent, order);
}

NavRequestId CancelNavigation(World& world, EntityId agent)
{
    return IssueOrder(world, agent, NavAgentRequest{});
}

NavAgentPhase EndedPhase(NavAgentFailure failure)
{
    return failure == NavAgentFailure::None ? NavAgentPhase::Arrived : NavAgentPhase::Failed;
}

NavRequestState ReadNavigation(const World& world, EntityId agent, NavRequestId request)
{
    const NavAgentRequest* order = world.TryGetIfRegistered<NavAgentRequest>(agent);
    if (order == nullptr || !request.IsValid())
        return {};
    if (order->Id != request)
        return { NavRequestStanding::Superseded, NavAgentPhase::Idle, NavAgentFailure::None };
    return ReadLatestNavigation(world, agent);
}

NavRequestState ReadLatestNavigation(const World& world, EntityId agent)
{
    const NavAgentRequest* order = world.TryGetIfRegistered<NavAgentRequest>(agent);
    const NavAgentProgress* progress = world.TryGetIfRegistered<NavAgentProgress>(agent);
    if (order == nullptr || progress == nullptr)
        return {};
    if (order->Ended)
        return { NavRequestStanding::Current, EndedPhase(order->Failure), order->Failure };
    if (!IsTakenUp(*order, *progress))
    {
        const NavAgentPhase pending =
            order->Kind == NavDestinationKind::None ? NavAgentPhase::Cancelled : NavAgentPhase::Planning;
        return { NavRequestStanding::Current, pending, NavAgentFailure::None };
    }
    return { NavRequestStanding::Current, progress->Phase, progress->Failure };
}
