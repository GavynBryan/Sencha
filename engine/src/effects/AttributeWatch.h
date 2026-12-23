#pragma once

#include <attributes/AttributeId.h>
#include <attributes/AttributeSet.h>
#include <ecs/CachedQuery.h>
#include <ecs/EntityId.h>
#include <effects/AttributeSettle.h>

#include <vector>

class AttributeRegistry;
class World;

// What each watched attribute last settled at on this machine, so a settle
// reports a crossing once and knows the value it crossed from. A World resource
// made the first time anything is watched.
struct AttributeWatch
{
    struct Row
    {
        EntityId Entity;
        AttributeId Attribute;
        float Settled = 0.0f;
        bool Seen = false;
    };

    // Sorted by entity, then attribute.
    std::vector<Row> Rows;
    std::vector<AttributeCrossing> Crossings;
    CachedQuery<Query<Read<AttributeSet>>> Sets;
};

// Remembers the Current of every watched attribute in `set` the watch has not
// met yet: what an effect found before it changed an entity no settle has seen.
void SeedAttributeWatch(World& world, EntityId entity, const AttributeSet& set, const AttributeRegistry& registry);
