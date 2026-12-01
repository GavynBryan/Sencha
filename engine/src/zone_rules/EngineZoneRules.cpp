#include <zone_rules/EngineZoneRules.h>

#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <movement/components/CharacterMovement.h>
#include <navigation/DockNavigation.h>
#include <navigation/NavAgent.h>
#include <navigation/ZoneNavigation.h>
#include <perception/ObservationMemory.h>
#include <physics/components/CharacterController.h>
#include <physics/components/RigidBody.h>
#include <projectile/ProjectileState.h>
#include <world/RuntimeWorld.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/ZoneRules.h>

#include <algorithm>

namespace
{
    float CapsuleHalfHeight(const CharacterController& capsule)
    {
        return std::max(0.0f, capsule.Height * 0.5f - capsule.Radius);
    }

    void ClassifyBodies(const ZoneCrossingChunk& chunk, std::span<ZoneCrossingRow> rows)
    {
        const auto bodies = chunk.TryRead<RigidBody>();
        for (std::size_t row = 0; row < bodies.size(); ++row)
            rows[row].Claim(bodies[row].Motion == BodyMotion::Dynamic ? ZoneCrossingRule::Crosses
                                                                      : ZoneCrossingRule::Never);
        const auto capsules = chunk.TryRead<CharacterController>();
        for (std::size_t row = 0; row < capsules.size(); ++row)
        {
            rows[row].CapsuleRadius = capsules[row].Radius;
            rows[row].CapsuleHalfHeight = CapsuleHalfHeight(capsules[row]);
        }
    }

    void ClassifyCharacters(const ZoneCrossingChunk& chunk, std::span<ZoneCrossingRow> rows)
    {
        if (!chunk.TryRead<CharacterMovement>().empty())
            for (ZoneCrossingRow& row : rows)
                row.Claim(ZoneCrossingRule::HomeBound);
    }

    void ClassifyFlights(const ZoneCrossingChunk& chunk, std::span<ZoneCrossingRow> rows)
    {
        const auto flights = chunk.TryRead<ProjectileFlight>();
        for (std::size_t row = 0; row < flights.size(); ++row)
            rows[row].Claim(flights[row].EndTick == 0 ? ZoneCrossingRule::Crosses : ZoneCrossingRule::Never);
    }

    std::optional<ZoneHunterTraits> CharacterTraits(const World& world, EntityId hunter)
    {
        ZoneHunterTraits traits;
        if (world.IsRegistered<NavAgent>())
            if (const NavAgent* agent = world.TryGet<NavAgent>(hunter))
                traits.Profile = std::string(agent->Profile.View());
        if (world.IsRegistered<CharacterController>())
            if (const CharacterController* capsule = world.TryGet<CharacterController>(hunter))
                traits.Lift = capsule->Radius + CapsuleHalfHeight(*capsule);
        return traits;
    }

    std::optional<EntityId> RememberedQuarry(const World& world, EntityId hunter, std::span<const EntityId> subjects)
    {
        return FreshestRemembered(world, hunter, subjects);
    }

    std::optional<Vec3d> NavigationLanding(const RuntimeWorld& runtime, const DockEndpoint& dock,
                                           const ZoneHunterTraits& traits)
    {
        NavQueryRequest request;
        if (const GameplayTagRegistry* tags = runtime.Entities().TryGetResource<GameplayTagRegistry>())
            request.Profile = tags->FindTag(traits.Profile);
        NavQueryContext context;
        const NavDockArrivalPoint arrival =
            NavDockArrival(FindZoneNavigation(runtime, dock.OtherZone), context, request, dock);
        return arrival.OnFloor ? arrival.Position + Vec3d::Up() * traits.Lift : arrival.Position;
    }
}

void RegisterEngineZoneRules(World& world)
{
    ZoneRules& rules = EnsureZoneRules(world);
    rules.Crossing.Register(&ClassifyBodies, ZoneRuleOwner::Engine);
    rules.Crossing.Register(&ClassifyCharacters, ZoneRuleOwner::Engine);
    rules.Crossing.Register(&ClassifyFlights, ZoneRuleOwner::Engine);
    rules.HunterTraits.Register(&CharacterTraits, ZoneRuleOwner::Engine);
    rules.HuntQuarry.Register(&RememberedQuarry, ZoneRuleOwner::Engine);
    rules.Landing.Register(&NavigationLanding, ZoneRuleOwner::Engine);
}
