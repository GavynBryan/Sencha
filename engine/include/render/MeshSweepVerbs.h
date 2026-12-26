#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>

class FixedSimulationLoop;
class World;

// The sweep operations' provider, over the World's MeshSweeps.
class MeshSweepOperations
{
public:
    MeshSweepOperations(World& world, const FixedSimulationLoop& clock)
        : Entities(&world)
        , Clock(&clock)
    {
    }

    SENCHA_LEASE("mesh.sweep.hold")
    SENCHA_LABEL("Hold sweep")
    SENCHA_PHRASE("Hold a sweep of {target} from {point}")
    SENCHA_CATEGORY("Presentation")
    SENCHA_DESCRIPTION("Tells the shader of the target's material how far something has swept over the mesh, and from "
                       "where. Held again by the same holder, it goes on from the amount it shows.")
    SENCHA_COSMETIC
    VerbAdmission Hold(
        const VerbInvocation& invocation,
        SENCHA_TARGET("target") SENCHA_LABEL("Target") SENCHA_DESCRIPTION("The entity whose mesh is swept.")
            EntityId target,
        SENCHA_ARG("point") SENCHA_LABEL("Point") SENCHA_DESCRIPTION("Where in the world it starts.") Vec3d point,
        SENCHA_ARG("amount") SENCHA_LABEL("Amount") SENCHA_DESCRIPTION("How far it goes: 0 nowhere, 1 all the way.")
            SENCHA_RANGE(0, 1) float amount = 1.0f,
        SENCHA_ARG("seconds") SENCHA_LABEL("Seconds") SENCHA_DESCRIPTION("How long it takes to get there, at one pace.")
            SENCHA_MIN(0) SENCHA_UNITS("s") float seconds = 0.0f);
    SENCHA_LEASE_RELEASE("mesh.sweep.hold")
    VerbAdmission EndHold(const VerbInvocation& invocation);

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    World* Entities;
    const FixedSimulationLoop* Clock;
};

#if !defined(SENCHA_CODEGEN)
#  include <render/MeshSweepVerbs.sencha.h>
#endif
