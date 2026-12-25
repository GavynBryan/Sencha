#pragma once

#include <ecs/Query.h>
#include <particles/ParticleEmitterComponent.h>
#include <particles/ParticleRuntime.h>

#include <optional>
#include <vector>

class DataAssetCache;
class StoragePartitionSet;
class World;

// Keeps anchored particle instances in step with the World, once per frame
// between ParticleRuntime::Admit and Advance (docs/particles/runtime.md,
// "Instance kinds"): places, hides, starts and ends them.
class ParticleAnchoring
{
public:
    void Place(World& world, const StoragePartitionSet& visible, double alpha, ParticleRuntime& runtime,
               DataAssetCache& effects);

private:
    struct Ending
    {
        ParticleEffectHandle Effect;
        ParticleEndPolicy Policy = ParticleEndPolicy::Expire;
    };

    // Tells each anchored instance of the frame's relocation of its anchor's root, if any.
    void NoteRelocations(const World& world, ParticleRuntime& runtime);
    void SweepPlaced(World& world, const StoragePartitionSet& visible, double alpha, ParticleRuntime& runtime,
                     DataAssetCache& effects);
    void PlaceAtAnchor(World& world, double alpha, ParticleRuntime& runtime, ParticleEffectHandle effect);

    std::optional<Query<Read<ParticleEmitterComponent>>> PlacedEmitters;
    std::vector<Ending> Endings;
    std::vector<ParticleEffectHandle> Following;
    // This frame, something in the World falls another way than it does, or did before it jumped.
    bool SomeGravityIsTurned = false;
};
