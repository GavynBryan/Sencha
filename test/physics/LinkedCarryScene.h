#pragma once

#include "CarryScene.h"
#include "LinkedScene.h"

#include <movement/components/LinkCrossing.h>

// Characters that carry bodies through the doorways between zones.
struct LinkedCarryScene : LinkedScene<CarryScene>
{
    LinkedCarryScene() { Step.GetCharacterMovers().RecordSweeps(true); }

    EntityId CharacterThatCrosses(const Transform3f& feet)
    {
        const EntityId character = CharacterStanding(feet);
        Entities().AddComponent<LinkCrossing>(character, LinkCrossing{});
        return character;
    }

protected:
    void AfterStep(PhysicsContext& context) override
    {
        Mover.Physics(context);
        Traversal->Physics(context);
        PropagateTransforms(Entities(), context.Partitions, TransformPropagationDomain::Simulation);
        FixedLogicContext logic{ .Config = context.Config, .Runtime = context.Runtime, .Time = context.Time,
                                 .Entities = context.Entities, .Partitions = context.Partitions };
        Traversal->FixedLogic(logic);
    }
};
