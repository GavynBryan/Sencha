#pragma once

#include <attributes/AttributeId.h>
#include <ecs/CachedQuery.h>
#include <ecs/EntityId.h>
#include <effects/ActiveEffect.h>
#include <effects/EffectId.h>

#include <cstdint>
#include <span>
#include <vector>

class StoragePartitionSet;
class World;

// Who moved a watched attribute's Base, and which way, since the last settle.
struct EffectCause
{
    EntityId Target;
    AttributeId Attribute;
    EntityId Instigator;
    bool Lowered = false;
};

// The effect passes' working state: the application counter the fold orders by,
// what changed since the attributes last resolved, and buffers kept so a pass
// allocates nothing once warm.
struct EffectPassState
{
    struct FoldEntry
    {
        EntityId Target;
        EffectId Def;
        std::uint64_t Sequence = 0;
        float Scale = 1.0f;
    };

    struct Override
    {
        AttributeId Attribute;
        std::int32_t Precedence = 0;
        EffectId Def;
    };

    // A periodic effect's pulse, applied once the pass has ended what expired.
    struct Pulse
    {
        EntityId Target;
        EffectId Def;
        std::uint64_t Sequence = 0;
        float Scale = 1.0f;
    };

    std::uint64_t NextSequence = 1;
    CachedQuery<Query<Read<ActiveEffect>>> Effects;
    std::vector<FoldEntry> Fold;
    std::vector<Pulse> Pulses;
    std::vector<Override> Overrides;
    std::vector<EntityId> Ending;
    // Targets whose Base or lasting effects changed since the last full resolve.
    std::vector<EntityId> Unresolved;
    std::vector<EffectCause> Causes;
    std::uint64_t NanWritesRefused = 0;
};

EffectPassState& PassStateOf(World& world);

// Keeps the latest cause per target, attribute and direction, so a World that
// never settles holds at most one of each.
void NoteCause(EffectPassState& state, const EffectCause& cause);

// Re-resolves the targets changed since the last full resolve, in active
// partitions, and forgets them.
void ResolveUnresolvedTargets(World& world, const StoragePartitionSet& partitions);
