#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/AuthoredQueryId.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>
#include <effects/EffectDefinitionData.h>
#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>
#include <physics/PhysicsQueries.h>
#include <strike/StrikeDelivery.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class AuthoredEventDispatcher;
class AuthoredQueryDispatcher;
struct LinkedRaycastHit;
struct FixedSimTime;
class FixedSimulationLoop;
class LocalCollisionSets;
class PhysicsWorld;
class World;

// The most an area strike reaches of what its effect can change; past it the rest are not struck, and counted.
inline constexpr std::size_t kMostAreaStrikes = 64;

// strike.trace and strike.area: strikes made at once, on the simulation authority
// alone (docs/gameplay/strikes.md). Whatever lets an actor strike -- a weapon in
// hand, being alive -- is the ability's to require, not these verbs'.
class StrikeOperations
{
public:
    struct Services
    {
        const PhysicsWorld* Physics = nullptr;
        // The static geometry at link apertures; without it a trace meets the level's there.
        const LocalCollisionSets* LocalCollision = nullptr;
        // Where a strike's projectile.hit is announced; none tells nobody.
        AuthoredEventDispatcher* Events = nullptr;
        // Answers a trace's hit scale query.
        const AuthoredQueryDispatcher* Queries = nullptr;
    };

    StrikeOperations(World& world, const FixedSimulationLoop& clock, const Services& services);

    SENCHA_VERB("strike.trace")
    SENCHA_LABEL("Strike along a ray")
    SENCHA_PHRASE("Strike what {instigator}'s aim meets within {range} with {effect}")
    SENCHA_CATEGORY("Strikes")
    SENCHA_DESCRIPTION("Strikes the first thing a ray from the instigator's aim meets, scattered within the spread, "
                       "through a world link for one hop.")
    VerbAnswer Trace(
        const VerbInvocation& invocation,
        SENCHA_ARG("instigator") SENCHA_LABEL("Instigator")
            SENCHA_DESCRIPTION("Who strikes: never struck by it, and credited with what it strikes.")
                EntityId instigator,
        SENCHA_ARG("effect") SENCHA_LABEL("Effect") SENCHA_DESCRIPTION("Applied to what it strikes.")
            SENCHA_DATA_ASSET(kEffectDefinitionType) AuthoredDataRef effect,
        SENCHA_ARG("range") SENCHA_LABEL("Range") SENCHA_DESCRIPTION("How far the ray reaches.")
            SENCHA_RANGE(0.001, 10000) SENCHA_UNITS("m") float range,
        SENCHA_ARG("spread") SENCHA_LABEL("Spread")
            SENCHA_DESCRIPTION("Degrees either side of the aim it may scatter by.")
            SENCHA_RANGE(0, 90) SENCHA_UNITS("degrees") float spread = 0.0f,
        SENCHA_ARG("kind") SENCHA_LABEL("Kind")
            SENCHA_DESCRIPTION(
                "A tag the projectile.hit occurrence carries, so a response can tell one strike from another.")
                std::optional<GameplayTagId> kind = std::nullopt,
        SENCHA_ARG("cue") SENCHA_LABEL("Cue")
            SENCHA_DESCRIPTION("Appended to the instigator's cue log where the ray leaves the instigator's side, "
                               "facing the way it went: where it ends, or the aperture of the first link it passes "
                               "through.")
                std::optional<GameplayTagId> cue = std::nullopt,
        SENCHA_ARG("impact_cue") SENCHA_LABEL("Impact cue")
            SENCHA_DESCRIPTION("Appended to the instigator's cue log where the ray meets something.")
                std::optional<GameplayTagId> impactCue = std::nullopt,
        SENCHA_ARG("hit_scale_query") SENCHA_LABEL("Hit scale query")
            SENCHA_DESCRIPTION("A query taking {target, region, kind} whose answer scales the effect.")
                std::optional<std::string_view> hitScaleQuery = std::nullopt);

    SENCHA_VERB("strike.area")
    SENCHA_LABEL("Strike an area")
    SENCHA_PHRASE("Have {instigator} strike within {radius} of {point} with {effect}")
    SENCHA_CATEGORY("Strikes")
    SENCHA_DESCRIPTION("Applies an effect to everything within a radius of a point, as a splash does, pushing outward "
                       "from it. Not a strike of each: nothing is told projectile.hit.")
    VerbAdmission Area(
        const VerbInvocation& invocation,
        SENCHA_ARG("instigator") SENCHA_LABEL("Instigator")
            SENCHA_DESCRIPTION("Who strikes, credited with what it reaches.") EntityId instigator,
        SENCHA_ARG("point") SENCHA_LABEL("Point") SENCHA_DESCRIPTION("The centre, in world space.") Vec3d point,
        SENCHA_ARG("radius") SENCHA_LABEL("Radius") SENCHA_MIN(0.001) SENCHA_UNITS("m") float radius,
        SENCHA_ARG("effect") SENCHA_LABEL("Effect") SENCHA_DESCRIPTION("Applied to what it reaches.")
            SENCHA_DATA_ASSET(kEffectDefinitionType) AuthoredDataRef effect,
        SENCHA_ARG("normal") SENCHA_LABEL("Normal")
            SENCHA_DESCRIPTION("Which way the surface it happened on faces; up when absent.") SENCHA_WIDGET("direction")
                std::optional<Vec3d> normal = std::nullopt,
        SENCHA_ARG("scale") SENCHA_LABEL("Scale") SENCHA_DESCRIPTION("Multiplies the effect's magnitudes.")
            SENCHA_MIN(0) float scale = 1.0f,
        SENCHA_ARG("needs_sight") SENCHA_LABEL("Needs sight")
            SENCHA_DESCRIPTION("Reaches only what has a clear line from the point.") bool needsSight = true,
        SENCHA_ARG("strikes_instigator") SENCHA_LABEL("Strikes instigator")
            SENCHA_DESCRIPTION("Whether the instigator is reached too.") bool strikesInstigator = false,
        SENCHA_ARG("cue") SENCHA_LABEL("Cue")
            SENCHA_DESCRIPTION("Appended to the instigator's cue log at the point, whatever it reaches.")
                std::optional<GameplayTagId> cue = std::nullopt);

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

    // Diagnostics.
    [[nodiscard]] std::uint64_t Traces() const { return TraceCount; }
    [[nodiscard]] std::uint64_t Struck() const { return StruckCount; }
    [[nodiscard]] std::uint64_t Areas() const { return AreaCount; }
    [[nodiscard]] std::uint64_t Reached() const { return ReachedCount; }
    [[nodiscard]] std::uint64_t BeyondMost() const { return BeyondMostCount; }

private:
    // Where a ray ended: what it met, where it left the instigator's side, where
    // its last leg set out from, which way, and how far along that leg.
    struct TraceEnd
    {
        RaycastHit Hit;
        Vec3d Point = Vec3d::Zero();
        Vec3d Leaves = Vec3d::Zero();
        Vec3d LegFrom = Vec3d::Zero();
        Vec3d LegDirection = Vec3d::Forward();
        float LegDistance = 0.0f;
    };

    [[nodiscard]] static TraceEnd EndOf(const LinkedRaycastHit& traced, const Vec3d& origin, const Vec3d& direction,
                                        float range);
    void StrikeAlong(EntityId instigator, EffectId effect, AuthoredQueryHandle scaleQuery, GameplayTagId kind,
                     const TraceEnd& end, const FixedSimTime& now);
    [[nodiscard]] EffectId EffectOf(AuthoredDataRef effect) const;
    [[nodiscard]] AuthoredQueryHandle ScaleQuery(std::string_view name);
    void Cue(EntityId instigator, std::uint16_t family, GameplayTagId cue, const Vec3d& point, const Vec3d& normal,
             EntityId target, std::uint64_t tick);

    World* Entities;
    const FixedSimulationLoop* Clock;
    Services Host;
    StrikeDelivery Delivery;
    std::string ScaleQueryName;
    AuthoredQueryHandle ScaleQueryHandle;
    std::vector<EntityId> Reach;
    std::uint64_t TraceCount = 0;
    std::uint64_t StruckCount = 0;
    std::uint64_t AreaCount = 0;
    std::uint64_t ReachedCount = 0;
    std::uint64_t BeyondMostCount = 0;
};

#if !defined(SENCHA_CODEGEN)
#  include <strike/StrikeVerbs.sencha.h>
#endif
