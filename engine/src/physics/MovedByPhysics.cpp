#include <physics/MovedByPhysics.h>

#include <ecs/World.h>
#include <physics/components/CharacterController.h>
#include <physics/components/RigidBody.h>
#include <world/transform/TransformComponents.h>

bool IsMovedByPhysics(const World& world, EntityId entity)
{
    while (entity.IsValid())
    {
        const RigidBody* body = world.TryGetIfRegistered<RigidBody>(entity);
        if ((body != nullptr && body->Motion != BodyMotion::Static)
            || world.TryGetIfRegistered<CharacterController>(entity) != nullptr)
            return true;
        const Parent* parent = world.TryGetIfRegistered<Parent>(entity);
        entity = parent != nullptr ? parent->Entity : EntityId{};
    }
    return false;
}
