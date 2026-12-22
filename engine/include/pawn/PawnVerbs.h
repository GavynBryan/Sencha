#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>

class World;

// What a level asks of a player's body. The pawn kit binds it.
class PawnOperations
{
public:
    explicit PawnOperations(World& world)
        : Entities(&world)
    {
    }

    // A placement (PlaceEntity), so the motor, the membership step and a
    // following focus all see a teleport, not a walk.
    SENCHA_VERB("pawn.return_to_start")
    SENCHA_LABEL("Return to start")
    SENCHA_CATEGORY("Pawn")
    SENCHA_DESCRIPTION("Puts a character back on its level's player start, at rest.")
    VerbAdmission ReturnToStart(SENCHA_TARGET("target") SENCHA_LABEL("Target")
                                    SENCHA_DESCRIPTION("The character returned.") EntityId target);

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    World* Entities;
};

#if !defined(SENCHA_CODEGEN)
#  include <pawn/PawnVerbs.sencha.h>
#endif
