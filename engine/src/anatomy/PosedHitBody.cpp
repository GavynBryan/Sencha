#include <anatomy/PosedHitBody.h>

#include <ecs/World.h>
#include <physics/PhysicsWorld.h>

void ReleaseParts(PhysicsWorld& simulation, PosedHitBody& hit)
{
    if (hit.Body.IsValid())
        simulation.RemoveBody(hit.Body);
    if (hit.Capsule.IsValid())
    {
        // The capsule may be gone already, and then this finds nothing to change.
        CollisionFilter collision = simulation.GetCollisionFilter(hit.Capsule);
        collision.Meets |= CollisionChannels::Shot;
        simulation.SetCollisionFilter(hit.Capsule, collision);
    }
    hit = {};
}

void ComponentTraits<PosedHitBody>::OnRemove(const PosedHitBody& hit, World& world, EntityId)
{
    const PosedHitBodyPhysics* physics = world.TryGetResource<PosedHitBodyPhysics>();
    if (physics == nullptr || physics->Simulation == nullptr)
        return;
    PosedHitBody held = hit;
    ReleaseParts(*physics->Simulation, held);
}
