#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <math/Vec.h>

#include <optional>

class World;

class AimQueries
{
public:
    explicit AimQueries(const World& entities)
        : Entities(entities)
    {
    }

    SENCHA_QUERY("aim.turned_toward")
    SENCHA_LABEL("Turned toward")
    SENCHA_PHRASE("{from} turned {share} of the way toward {toward}")
    SENCHA_CATEGORY("Aim")
    SENCHA_DESCRIPTION("A direction turned part of the way toward another. Asked every tick of its own last answer, it "
                       "trails the other: a share of 0.2 is most of the way there in a sixth of a second.")
    std::optional<Vec3d> TurnedToward(
        SENCHA_ARG("from") SENCHA_LABEL("From") Vec3d from, SENCHA_ARG("toward") SENCHA_LABEL("Toward") Vec3d toward,
        SENCHA_ARG("share") SENCHA_LABEL("Share") SENCHA_DESCRIPTION("How much of the turn: 0 none of it, 1 all of it.")
            SENCHA_RANGE(0, 1) float share) const;

    [[nodiscard]] const World& AuthoredWorld() const { return Entities; }

private:
    const World& Entities;
};

#if !defined(SENCHA_CODEGEN)
#  include <controller/AimQueries.sencha.h>
#endif
