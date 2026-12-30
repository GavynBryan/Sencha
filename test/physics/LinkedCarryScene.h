#pragma once

#include "CarryScene.h"
#include "LinkedScene.h"

#include <movement/components/LinkCrossing.h>

#include <functional>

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

    // Run in each tick after the characters have moved and before anyone goes through a link.
    std::function<void()> BeforeCrossings;

protected:
    void AfterStep(PhysicsContext& context) override
    {
        Mover.Physics(context);
        if (BeforeCrossings)
            BeforeCrossings();
        Traversal->Physics(context);
        PropagateTransforms(Entities(), context.Partitions, TransformPropagationDomain::Simulation);
        FixedLogicContext logic{ .Config = context.Config, .Runtime = context.Runtime, .Time = context.Time,
                                 .Entities = context.Entities, .Partitions = context.Partitions };
        Traversal->FixedLogic(logic);
    }
};
