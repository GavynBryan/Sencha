#pragma once

#include <attributes/AttributeId.h>
#include <ecs/EntityId.h>

#include <span>

class StoragePartitionSet;
class World;

// One watched attribute passing one of its thresholds between two settles.
struct AttributeCrossing
{
    EntityId Entity;
    AttributeId Attribute;
    float Threshold = 0.0f;
    float Before = 0.0f;
    float After = 0.0f;
    // Fell to or below the threshold; otherwise rose above it.
    bool Fell = false;
    // Who applied the latest effect that moved it this way this tick; none when
    // no effect did (a bound moved, a lasting effect ended, a snapshot arrived).
    EntityId Instigator;
};

// The one point in a tick after which attributes are final: on the authority it
// re-resolves what changed since the tick's resolve and holds it to its limits.
// Then, on every machine, each watched attribute is compared with what it last
// settled at. Answers the crossings, in order, valid until the next settle;
// docs/gameplay/abilitykit.md, "Settling".
std::span<const AttributeCrossing> SettleAttributes(World& world, const StoragePartitionSet& partitions);

// A crossing nobody could be told of: the next settle offers it again while
// the attribute stays across.
void RetryAttributeCrossing(World& world, const AttributeCrossing& crossing);
