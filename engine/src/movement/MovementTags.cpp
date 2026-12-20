#include <movement/MovementTags.h>

#include <gameplay_tags/GameplayTagRegistry.h>

MovementTags RegisterMovementTags(GameplayTagRegistry& registry)
{
    MovementTags tags;
    tags.Controlled = registry.RegisterTag("movement.controlled").value_or(GameplayTagId{});
    tags.Grounded   = registry.RegisterTag("movement.grounded").value_or(GameplayTagId{});
    registry.SetProjected(tags.Grounded, kSupportTagProjection);
    tags.InFluid = registry.RegisterTag("movement.in_fluid").value_or(GameplayTagId{});
    tags.Submerged = registry.RegisterTag("movement.submerged").value_or(GameplayTagId{});
    for (const GameplayTagId fromImmersion : { tags.InFluid, tags.Submerged })
        registry.SetProjected(fromImmersion, kImmersionTagProjection);
    return tags;
}
