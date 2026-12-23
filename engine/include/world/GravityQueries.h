#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <optional>

class World;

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
    SENCHA_CATEGORY("Entity")
    SENCHA_DESCRIPTION("Which way is down for an entity, how hard it pulls in metres per second squared, and whether "
                       "that way is the world's.")
    std::optional<EntityGravityAnswer> OfEntity(SENCHA_ARG("target") SENCHA_LABEL("Target") EntityId target) const;

private:
    const World& Entities;
};

#if !defined(SENCHA_CODEGEN)
#  include <world/GravityQueries.sencha.h>
#endif
