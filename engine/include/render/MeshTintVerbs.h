#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <presentation/EffectTiming.h>

class FixedSimulationLoop;
class World;

// The tint operations' provider, over the World's MeshTints.
class MeshTintOperations
{
public:
    MeshTintOperations(World& world, const FixedSimulationLoop& clock)
        : Entities(&world)
        , Clock(&clock)
    {
    }

    SENCHA_VERB("mesh.tint")
    SENCHA_LABEL("Flash tint")
    SENCHA_PHRASE("Flash {color} over {target}")
    SENCHA_CATEGORY("Presentation")
    SENCHA_DESCRIPTION("Lays a colour over the target's mesh once.")
    SENCHA_COSMETIC
    VerbAdmission Flash(
        const VerbInvocation& invocation,
        SENCHA_TARGET("target") SENCHA_LABEL("Target") SENCHA_DESCRIPTION("The entity whose mesh takes the colour.")
            EntityId target,
        SENCHA_ARG("color") SENCHA_LABEL("Color") SENCHA_DESCRIPTION("Linear red, green and blue.")
            SENCHA_WIDGET("color") SENCHA_RANGE(0, 1) Vec3d color,
        SENCHA_ARG("amount") SENCHA_LABEL("Amount")
            SENCHA_DESCRIPTION("How much of the mesh's own colour it hides: 0 none, 1 all of it.") SENCHA_RANGE(0, 1)
                float amount = 1.0f,
        SENCHA_ARG("glow") SENCHA_LABEL("Glow") SENCHA_DESCRIPTION("How many times the colour is added as light.")
            SENCHA_RANGE(0, 1000) float glow = 0.0f,
        SENCHA_ARG("attack") SENCHA_LABEL("Attack") SENCHA_DESCRIPTION("Rising from nothing.") SENCHA_MIN(0)
            SENCHA_UNITS("s") float attack = 0.0f,
        SENCHA_ARG("hold") SENCHA_LABEL("Hold") SENCHA_DESCRIPTION("At full strength.") SENCHA_MIN(0)
            SENCHA_UNITS("s") float hold = 0.0f,
        SENCHA_ARG("release") SENCHA_LABEL("Release") SENCHA_DESCRIPTION("Fading back to nothing.") SENCHA_MIN(0)
            SENCHA_UNITS("s") float release = 0.15f);

    SENCHA_LEASE("mesh.tint.hold")
    SENCHA_LABEL("Hold tint")
    SENCHA_PHRASE("Hold {color} over {target}")
    SENCHA_CATEGORY("Presentation")
    SENCHA_DESCRIPTION("Lays a colour over the target's mesh while held. Held again by the same holder, it eases from "
                       "what it shows to the new colour.")
    SENCHA_COSMETIC
    VerbAdmission Hold(
        const VerbInvocation& invocation,
        SENCHA_TARGET("target") SENCHA_LABEL("Target") SENCHA_DESCRIPTION("The entity whose mesh takes the colour.")
            EntityId target,
        SENCHA_ARG("color") SENCHA_LABEL("Color") SENCHA_DESCRIPTION("Linear red, green and blue.")
            SENCHA_WIDGET("color") SENCHA_RANGE(0, 1) Vec3d color,
        SENCHA_ARG("amount") SENCHA_LABEL("Amount")
            SENCHA_DESCRIPTION("How much of the mesh's own colour it hides: 0 none, 1 all of it.") SENCHA_RANGE(0, 1)
                float amount = 1.0f,
        SENCHA_ARG("glow") SENCHA_LABEL("Glow") SENCHA_DESCRIPTION("How many times the colour is added as light.")
            SENCHA_RANGE(0, 1000) float glow = 0.0f,
        SENCHA_ARG("attack") SENCHA_LABEL("Attack") SENCHA_DESCRIPTION("Easing to it from what is shown.")
            SENCHA_MIN(0) SENCHA_UNITS("s") float attack = 0.0f,
        SENCHA_ARG("release") SENCHA_LABEL("Release") SENCHA_DESCRIPTION("Fading out once let go.") SENCHA_MIN(0)
            SENCHA_UNITS("s") float release = 0.0f);
    SENCHA_LEASE_RELEASE("mesh.tint.hold")
    VerbAdmission EndHold(const VerbInvocation& invocation);

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    World* Entities;
    const FixedSimulationLoop* Clock;
};

#if !defined(SENCHA_CODEGEN)
#  include <render/MeshTintVerbs.sencha.h>
#endif
