#include <navigation/NavigationComponentRegistration.h>

#include <navigation/NavAgentRequests.h>
#include <world/relocation/RelocationRules.h>

#include <utility>

namespace
{
    void OrderAgain(void*, World& world, EntityId agent, const RelocationFrame&)
    {
        const NavAgentRequest* order = std::as_const(world).TryGet<NavAgentRequest>(agent);
        if (order == nullptr || order->Kind == NavDestinationKind::None || order->Ended)
            return;
        NavDestination destination;
        destination.Kind = order->Kind;
        // A point is a place in the world, not on the agent: it stays where it was.
        destination.Point = order->Point;
        destination.Target = order->Target;
        destination.Follow = order->Follow;
        destination.ArriveRadius = order->ArriveRadius;
        destination.SpeedScale = order->SpeedScale;
        (void)RequestNavigation(world, agent, destination);
    }
}

void RegisterNavigationRelocation(World& world)
{
    SetRelocationRule<NavAgentRequest>(world, RelocationRuleKind::Maps, &OrderAgain);
}
