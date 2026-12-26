#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <cstdint>
#include <optional>
#include <string>

class World;

// Who last turned it, on this machine.
struct SENCHA_RECORD EntityGravityChangeAnswer
{
    SENCHA_FIELD("cause")
    SENCHA_LABEL("Cause")
    std::string Cause;

    SENCHA_FIELD("source")
    SENCHA_LABEL("Source")
    std::optional<EntityId> Source;

    SENCHA_FIELD("tick")
    SENCHA_LABEL("Tick")
    std::int64_t Tick = 0;

    SENCHA_FIELD("up_before")
    SENCHA_LABEL("Up before")
    Vec3d UpBefore = Vec3d::Up();
};

struct SENCHA_RECORD EntityGravityAnswer
{
    SENCHA_FIELD("down")
    SENCHA_LABEL("Down")
    Vec3d Down = -Vec3d::Up();

    SENCHA_FIELD("strength")
    SENCHA_LABEL("Strength")
    float Strength = 0.0f;

    SENCHA_FIELD("is_the_worlds")
    SENCHA_LABEL("Is the world's")
    bool IsTheWorlds = true;

    // None where nothing has turned it since it was made or loaded.
    SENCHA_FIELD("changed")
    SENCHA_LABEL("Changed")
    std::optional<EntityGravityChangeAnswer> Changed;
};

class GravityQueries
{
public:
    explicit GravityQueries(const World& entities)
        : Entities(entities)
    {
    }

    SENCHA_QUERY("entity.gravity")
    SENCHA_LABEL("Gravity")
    SENCHA_PHRASE("{target}'s gravity")
    SENCHA_CATEGORY("Entity")
    SENCHA_DESCRIPTION("Which way is down for an entity, how hard it pulls in metres per second squared, whether that "
                       "way is the world's, and who last turned it.")
    std::optional<EntityGravityAnswer> OfEntity(SENCHA_ARG("target") SENCHA_LABEL("Target") EntityId target) const;

private:
    const World& Entities;
};

#if !defined(SENCHA_CODEGEN)
#  include <world/GravityQueries.sencha.h>
#endif
