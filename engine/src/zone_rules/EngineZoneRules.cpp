#include <zone_rules/EngineZoneRules.h>

#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/MovementTuning.h>
#include <navigation/DockNavigation.h>
#include <navigation/NavAgent.h>
#include <navigation/NavAgentRequests.h>
#include <navigation/ZoneNavigation.h>
#include <perception/ObservationMemory.h>
#include <perception/ObservationMemorySystem.h>
#include <physics/components/CharacterController.h>
#include <physics/components/RigidBody.h>
#include <world/GravityFrame.h>
#include <world/RuntimeWorld.h>
#include <world/transform/TransformComponents.h>
#include <zone/WorldPartitionManifest.h>
#include <zone/ZoneRules.h>

#include <algorithm>

namespace
{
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
            rows[row].CapsuleHalfHeight = CapsuleHalfSegment(capsules[row]);
        }
        const auto frames = chunk.TryRead<GravityFrame>();
        for (std::size_t row = 0; row < frames.size(); ++row)
            rows[row].CapsuleUp = GravityIn(Gravity{}, frames[row]).Up;
    }

    void ClassifyCharacters(const ZoneCrossingChunk& chunk, std::span<ZoneCrossingRow> rows)
    {
        if (chunk.TryRead<CharacterMovement>().empty())
            return;
        for (ZoneCrossingRow& row : rows)
        {
            row.Claim(ZoneCrossingRule::HomeBound);
            row.CarriesLogic = true;
        }
    }

    // A route is planned over floors as they lie, so an agent takes only a link that leaves them level.
    void ClassifyNavigatingAgents(const ZoneCrossingChunk& chunk, std::span<ZoneCrossingRow> rows)
    {
        if (chunk.TryRead<NavAgent>().empty())
            return;
        for (ZoneCrossingRow& row : rows)
            row.Upright = true;
    }

    std::optional<ZoneHunterTraits> CharacterTraits(const World& world, EntityId hunter)
    {
        ZoneHunterTraits traits;
        if (world.IsRegistered<NavAgent>())
            if (const NavAgent* agent = world.TryGet<NavAgent>(hunter))
                traits.Profile = std::string(agent->Profile.View());
        if (world.IsRegistered<CharacterController>())
            if (const CharacterController* capsule = world.TryGet<CharacterController>(hunter))
                traits.Lift = capsule->Radius + CapsuleHalfSegment(*capsule);
        if (world.IsRegistered<ResolvedMovementTuning>())
            if (const ResolvedMovementTuning* movement = world.TryGet<ResolvedMovementTuning>(hunter))
                traits.Speed = movement->MaxSpeed;
        return traits;
    }

    std::optional<EntityId> RememberedQuarry(const World& world, EntityId hunter, std::span<const EntityId> subjects)
    {
        return FreshestRemembered(world, hunter, subjects);
    }

    // It remembers the quarry where it stands now and is sent after it, as if it had just seen it.
    bool TellWhomItHunts(World& world, EntityId hunter, EntityId quarry)
    {
        const WorldTransform* at = world.IsAlive(quarry) ? world.TryGet<WorldTransform>(quarry) : nullptr;
        if (at == nullptr)
            return false;
        if (world.IsRegistered<ObservationMemory>())
            if (ObservationMemory* memory = world.TryGet<ObservationMemory>(hunter))
                RememberObservation(world, *memory,
                                    Observation{ .Observer = hunter, .Sense = {}, .Subject = quarry, .Position = at->Value.Position });
        if (world.IsRegistered<NavAgent>() && world.HasComponent<NavAgent>(hunter))
            (void)RequestNavigation(world, hunter, NavDestination::AtEntity(quarry, true));
        return true;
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
    rules.Crossing.Register(&ClassifyNavigatingAgents, ZoneRuleOwner::Engine);
    rules.HunterTraits.Register(&CharacterTraits, ZoneRuleOwner::Engine);
    rules.HuntQuarry.Register(&RememberedQuarry, ZoneRuleOwner::Engine);
    rules.HuntHandOff.Register(&TellWhomItHunts, ZoneRuleOwner::Engine);
    rules.Landing.Register(&NavigationLanding, ZoneRuleOwner::Engine);
}
