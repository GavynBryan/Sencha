#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <world/GravityFrame.h>

class FixedSimulationLoop;
class World;

class GravityOperations
{
public:
    GravityOperations(World& world, const FixedSimulationLoop& clock)
        : Entities(&world)
        , Clock(&clock)
    {
    }

    SENCHA_VERB("entity.gravity.set")
    SENCHA_LABEL("Set gravity")
    SENCHA_PHRASE("Turn {target}'s gravity so that up is {up}")
    SENCHA_CATEGORY("Entity")
    SENCHA_DESCRIPTION("Turns which way is up for a character, so that it falls to whatever is the other way. "
                       "(0, 1, 0) sets it back to the world's.")
    VerbAdmission Set(
        const VerbInvocation& invocation,
        SENCHA_TARGET("target", GravityFrame) SENCHA_LABEL("Target") SENCHA_DESCRIPTION("The character turned.")
            EntityId target,
        SENCHA_ARG("up") SENCHA_LABEL("Up") SENCHA_DESCRIPTION("Which way is up for it, in world space. Any length but zero.")
            SENCHA_WIDGET("direction") Vec3d up);

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    World* Entities;
    const FixedSimulationLoop* Clock;
};

#if !defined(SENCHA_CODEGEN)
#  include <world/GravityVerbs.sencha.h>
#endif
