#pragma once

#include <assets/data/DataAssetHandle.h>
#include <presentation/PresentationContributions.h>
#include <presentation/PresentationOwner.h>

#include <vector>

class World;

struct MixStateHold
{
    PresentationOwner Owner;
};

// A World resource: who holds which mix state. A state held twice is in force once.
// Docs: docs/audio/mix-states.md.
struct MixStateHolds
{
    PresentationContributions<DataAssetHandle, MixStateHold> ByState;
};

// Does not keep the state loaded: whoever calls this does. With no holder entity, it lasts until released.
void HoldMixState(World& world, DataAssetHandle state, const PresentationOwner& owner);
void ReleaseMixStatesHeldBy(World& world, const PresentationOwner& owner);
void ReleaseMixStatesOf(World& world, PresentationWriterId writer);
void SweepMixStateHolders(World& world);
void AppendHeldMixStates(const World& world, std::vector<DataAssetHandle>& held);
