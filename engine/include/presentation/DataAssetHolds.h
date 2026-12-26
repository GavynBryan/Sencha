#pragma once

#include <assets/data/DataAssetHandle.h>
#include <ecs/World.h>
#include <presentation/PresentationContributions.h>
#include <presentation/PresentationOwner.h>

#include <vector>

struct DataAssetHold
{
    PresentationOwner Owner;
    int Order = 0; // for a kind of which one wins
};

// A World resource: who holds which data asset of one kind in force. `Kind` is its C++ type, such as MusicTrack.
// Docs: docs/renderer/presentation-contributions.md.
template <typename Kind>
struct DataAssetHolds
{
    PresentationContributions<DataAssetHandle, DataAssetHold> ByAsset;
};

// In place of another the same owner holds. Does not keep the asset loaded: whoever calls this does.
// With no holder entity, it lasts until released.
template <typename Kind>
void HoldDataAsset(World& world, DataAssetHandle asset, const PresentationOwner& owner, int order = 0)
{
    if (!world.HasResource<DataAssetHolds<Kind>>())
        world.AddResource<DataAssetHolds<Kind>>();
    auto& holds = world.GetResource<DataAssetHolds<Kind>>().ByAsset;
    holds.RemoveWhere([&](DataAssetHandle other, const DataAssetHold& hold) { return other != asset && hold.Owner == owner; },
                      [](DataAssetHandle, const DataAssetHold&) {});
    (void)holds.Set(asset, { .Owner = owner, .Order = order });
}

template <typename Kind>
void ReleaseDataAssetsHeldBy(World& world, const PresentationOwner& owner)
{
    if (auto* holds = world.TryGetResource<DataAssetHolds<Kind>>())
        holds->ByAsset.RemoveWhere([&](DataAssetHandle, const DataAssetHold& hold) { return hold.Owner == owner; },
                                   [](DataAssetHandle, const DataAssetHold&) {});
}

template <typename Kind>
void ReleaseDataAssetsOf(World& world, PresentationWriterId writer)
{
    if (auto* holds = world.TryGetResource<DataAssetHolds<Kind>>())
        holds->ByAsset.ClearWriter(writer, [](DataAssetHandle, const DataAssetHold&) {});
}

template <typename Kind>
void SweepDataAssetHolders(World& world)
{
    if (auto* holds = world.TryGetResource<DataAssetHolds<Kind>>())
        holds->ByAsset.SweepDeadHolders([&](EntityId holder) { return world.IsAlive(holder); },
                                        [](DataAssetHandle, const DataAssetHold&) {});
}

// `visit(asset, holds)` for each asset held, in no meaningful order.
template <typename Kind, typename Visit>
void ForEachDataAssetHeld(const World& world, Visit&& visit)
{
    if (const auto* holds = world.TryGetResource<DataAssetHolds<Kind>>())
        holds->ByAsset.ForEachKey(visit);
}
