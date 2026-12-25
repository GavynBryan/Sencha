#include <anatomy/PosedHitBody.h>

#include <anatomy/CharacterPartsBodies.h>
#include <ecs/World.h>

void ComponentTraits<PosedHitBody>::OnRemove(const PosedHitBody& hit, World& world, EntityId)
{
    if (CharacterPartsBodies* bodies = world.TryGetResource<CharacterPartsBodies>(); bodies != nullptr && hit.Body.IsValid())
        bodies->Remove(hit.Struck, hit.Body);
}
