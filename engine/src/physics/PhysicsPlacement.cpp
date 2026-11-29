#include <physics/PhysicsRegistration.h>

#include <ecs/World.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsWorld.h>
#include <world/relocation/EntityPlacement.h>
#include <world/transform/TransformComponents.h>

#include <utility>

namespace
{
    // A live body's pose is pulled from the backend each step, so a placement
    // the backend never heard of is undone by the next one.
    void MirrorBody(void* context, World& world, EntityId entity, const Vec3d& position)
    {
        if (!world.IsRegistered<PhysicsBodyLink>())
            return;
        const World& reader = world;
        const PhysicsBodyLink* link = reader.TryGet<PhysicsBodyLink>(entity);
        if (link == nullptr || !link->Body.IsValid())
            return;
        const WorldTransform* placed = reader.TryGet<WorldTransform>(entity);
        const LocalTransform* local = reader.TryGet<LocalTransform>(entity);
        const Quatf rotation = placed != nullptr ? placed->Value.Rotation : local->Value.Rotation;
        static_cast<PhysicsWorld*>(context)->TeleportBody(link->Body, position, rotation);
    }

    void MirrorMover(void* context, World& world, EntityId entity, const Vec3d& position)
    {
        if (world.IsRegistered<CharacterMoverLink>() && std::as_const(world).TryGet<CharacterMoverLink>(entity) != nullptr)
            (void)static_cast<CharacterMoverPool*>(context)->RestorePosition(world, entity, position);
    }
}

void InstallPhysicsPlacement(World& world, PhysicsWorld& simulation, CharacterMoverPool& movers)
{
    PlacementMirrors& mirrors = world.HasResource<PlacementMirrors>() ? world.GetResource<PlacementMirrors>()
                                                                      : world.AddResource<PlacementMirrors>();
    mirrors.Register(&simulation, &MirrorBody);
    mirrors.Register(&movers, &MirrorMover);
}
