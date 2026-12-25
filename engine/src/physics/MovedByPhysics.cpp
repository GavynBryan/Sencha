#include <physics/MovedByPhysics.h>

#include <ecs/World.h>
#include <physics/components/CharacterController.h>
#include <physics/components/RigidBody.h>
#include <world/transform/NearestAbove.h>

bool IsMovedByPhysics(const World& world, EntityId entity)
{
    const EntityId moved = NearestAtOrAbove(world, entity, [&](EntityId at) {
        const RigidBody* body = world.TryGetIfRegistered<RigidBody>(at);
        return (body != nullptr && body->Motion != BodyMotion::Static)
            || world.TryGetIfRegistered<CharacterController>(at) != nullptr;
    });
    return moved.IsValid();
}
