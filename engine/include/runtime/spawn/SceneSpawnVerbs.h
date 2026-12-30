#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbInvocation.h>
#include <authored/VerbResult.h>
#include <core/assets/AssetRef.h>
#include <core/metadata/EnumSchema.h>
#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>

#include <array>
#include <cstdint>

class HeldSceneSpawns;
class LocalCollisionSets;
class RuntimeWorld;
class SceneSpawnService;
class World;

enum class SceneSpawnRefusal : std::uint8_t
{
    None,
    NoPlace,
    NoZone,
};

template <>
struct EnumSchema<SceneSpawnRefusal>
{
    static constexpr std::array Values = {
        EnumValue{ SceneSpawnRefusal::None, "none" },
        EnumValue{ SceneSpawnRefusal::NoPlace, "no_place", "No place", "The entity to spawn at stands nowhere." },
        EnumValue{ SceneSpawnRefusal::NoZone, "no_zone", "No zone", "No loaded zone holds the place." },
    };
};

// Spawns scenes for authored logic: to stay, through the zone's gained members, or while held.
class SceneSpawnOperations
{
public:
    // `sets`, where the game has physics, says which openings an entity reaches through.
    SceneSpawnOperations(RuntimeWorld& runtime, const SceneSpawnService& spawns, HeldSceneSpawns& held,
                         const LocalCollisionSets* sets = nullptr)
        : Runtime(&runtime)
        , Spawns(&spawns)
        , Held(&held)
        , Sets(sets)
    {
    }

    SENCHA_VERB("scene.spawn")
    SENCHA_LABEL("Spawn scene")
    SENCHA_PHRASE("Spawn {scene} at {at}")
    SENCHA_CATEGORY("Scene")
    SENCHA_REFUSES("no_place,no_zone")
    SENCHA_DESCRIPTION("Makes a scene that stays and is saved with the zone it stands in. The scene has one entity at "
                       "its top. Scene spawned is announced at the same entity once it is here.")
    VerbRefusal<SceneSpawnRefusal> Spawn(
        SENCHA_ARG("scene") SENCHA_LABEL("Scene") SENCHA_ASSET(Scene) const AssetRef& scene,
        SENCHA_TARGET("at") SENCHA_LABEL("At")
            SENCHA_DESCRIPTION("The entity whose place and heading it takes. It falls the way that entity does, or "
                               "at something with no gravity of its own, such as a marker, as the scene says.")
                EntityId at);

    SENCHA_LEASE("scene.spawn_hold")
    SENCHA_LABEL("Hold spawned scene")
    SENCHA_PHRASE("Keep {scene} spawned at {at}")
    SENCHA_CATEGORY("Scene")
    SENCHA_REFUSES("no_place,no_zone")
    SENCHA_DESCRIPTION("Makes a scene that is there while held. Complete once everything at its top is gone, and "
                       "failed if it cannot be made or its zone unloads. Letting go removes what is left.")
    SENCHA_COMPLETES
    VerbRefusal<SceneSpawnRefusal> Hold(
        const VerbInvocation& invocation,
        SENCHA_ARG("scene") SENCHA_LABEL("Scene") SENCHA_ASSET(Scene) const AssetRef& scene,
        SENCHA_ARG("at") SENCHA_LABEL("At")
            SENCHA_DESCRIPTION("The entity whose place and heading it takes. It falls the way that entity does, or "
                               "at something with no gravity of its own, such as a marker, as the scene says.")
                EntityId at);
    SENCHA_LEASE_RELEASE("scene.spawn_hold")
    VerbAdmission LetGo(const VerbInvocation& invocation);
    SENCHA_LEASE_STANDING("scene.spawn_hold")
    LeaseStanding HoldStanding(const LeaseOwner& owner) const;

    [[nodiscard]] const World& AuthoredWorld() const;

private:
    RuntimeWorld* Runtime;
    const SceneSpawnService* Spawns;
    HeldSceneSpawns* Held;
    const LocalCollisionSets* Sets;
};

#if !defined(SENCHA_CODEGEN)
#  include <runtime/spawn/SceneSpawnVerbs.sencha.h>
#endif
