#include <world/transform/PresentationOffset.h>

#include <ecs/World.h>

void SetPresentationOffset(World& world, EntityId entity, const Transform3f& offset)
{
    if (!entity.IsValid() || !world.IsAlive(entity) || !world.IsRegistered<PresentationOffset>())
        return;
    if (PresentationOffset* current = world.TryGet<PresentationOffset>(entity))
        current->Value = offset;
    else if (offset != Transform3f::Identity())
        world.AddComponent<PresentationOffset>(entity, PresentationOffset{ offset });
}
