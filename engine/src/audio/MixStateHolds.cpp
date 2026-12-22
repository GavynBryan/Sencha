#include <audio/MixStateHolds.h>

#include <ecs/World.h>

void HoldMixState(World& world, DataAssetHandle state, const PresentationOwner& owner)
{
    if (!world.HasResource<MixStateHolds>())
        world.AddResource<MixStateHolds>();
    (void)world.GetResource<MixStateHolds>().ByState.Set(state, { .Owner = owner });
}

void ReleaseMixStatesHeldBy(World& world, const PresentationOwner& owner)
{
    if (MixStateHolds* holds = world.TryGetResource<MixStateHolds>())
        holds->ByState.RemoveWhere([&](DataAssetHandle, const MixStateHold& hold) { return hold.Owner == owner; },
                                   [](DataAssetHandle, const MixStateHold&) {});
}

void ReleaseMixStatesOf(World& world, PresentationWriterId writer)
{
    if (MixStateHolds* holds = world.TryGetResource<MixStateHolds>())
        holds->ByState.ClearWriter(writer, [](DataAssetHandle, const MixStateHold&) {});
}

void SweepMixStateHolders(World& world)
{
    if (MixStateHolds* holds = world.TryGetResource<MixStateHolds>())
        holds->ByState.SweepDeadHolders([&](EntityId holder) { return world.IsAlive(holder); },
                                        [](DataAssetHandle, const MixStateHold&) {});
}

void AppendHeldMixStates(const World& world, std::vector<DataAssetHandle>& held)
{
    if (const MixStateHolds* holds = world.TryGetResource<MixStateHolds>())
        holds->ByState.ForEachKey(
            [&](DataAssetHandle state, const std::vector<MixStateHold>&) { held.push_back(state); });
}
