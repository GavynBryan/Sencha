#include <zone_rules/EngineZoneRules.h>

#include <ecs/World.h>
#include <movement/components/CharacterMovement.h>
#include <navigation/DockNavigation.h>
#include <perception/ObservationMemory.h>
#include <physics/components/CharacterController.h>
#include <physics/components/RigidBody.h>
#include <projectile/ProjectileState.h>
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

    std::optional<EntityId> RememberedQuarry(const World& world, EntityId hunter, std::span<const EntityId> subjects)
    {
        return FreshestRemembered(world, hunter, subjects);
    }
}

void RegisterEngineZoneRules(World& world)
{
    ZoneRules& rules = EnsureZoneRules(world);
    rules.Crossing.Register(&ClassifyBodies, ZoneRuleOwner::Engine);
    rules.Crossing.Register(&ClassifyCharacters, ZoneRuleOwner::Engine);
    rules.Crossing.Register(&ClassifyFlights, ZoneRuleOwner::Engine);
    rules.HuntQuarry.Register(&RememberedQuarry, ZoneRuleOwner::Engine);
    rules.Landing.Register(&NavZoneLanding, ZoneRuleOwner::Engine);
}
