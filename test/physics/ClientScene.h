#pragma once

#include "CarryScene.h"

#include <world/SimulationAuthority.h>
#include <world/SimulationTimeline.h>
#include <world/transform/TransformHistory.h>

// A scene as a client has it: another machine simulates everything but the character this one predicts.
class ClientScene : public CarryScene
{
public:
    ClientScene() { FollowAnother(true); }

    void FollowAnother(bool follow) { Entities().SetResource(SimulationAuthority{ .Authoritative = !follow }); }

    EntityId Predicted(const Vec3d& feet)
    {
        const EntityId character = Character(feet);
        Entities().SetResource(PredictedSimulation{ .Entity = character });
        return character;
    }

    // What the other machine says of a body, as playback writes it before the step.
    void Told(EntityId body, const Vec3d& position) { Entities().TryGet<LocalTransform>(body)->Value.Position = position; }
    Vec3d VelocityOf(EntityId body) { return Simulation().GetLinearVelocity(BodyOf(body)); }

protected:
    void AfterStep(PhysicsContext& context) override
    {
        CarryScene::AfterStep(context);
        CaptureWorldTransformHistory(Entities(), context.Partitions, false);
    }
};
