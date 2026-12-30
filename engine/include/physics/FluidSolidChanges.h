#pragma once

#include <ecs/CachedQuery.h>
#include <ecs/EntityId.h>
#include <physics/components/FluidSolid.h>
#include <physics/components/FluidSolidTile.h>

#include <span>
#include <vector>

class StoragePartitionSet;
class World;

// Which FluidSolidTiles are new, hold a slab of another shape or are gone since it last looked. What is made from a
// tile's slab asks one of its own when to make it again.
class FluidSolidChanges
{
public:
    void Find(const World& world, const StoragePartitionSet& partitions);

    [[nodiscard]] std::span<const EntityId> Changed() const { return ChangedTiles; }
    [[nodiscard]] std::span<const EntityId> Gone() const { return GoneTiles; }

private:
    struct SeenTile
    {
        EntityId Tile{};
        FluidSolidCornerWords Corners{};
        FluidSolidCornerWords Outline{};
    };

    CachedQuery<Query<Read<FluidSolidTile>, With<FluidSolid>>> Tiles;
    std::vector<SeenTile> Seen;
    std::vector<EntityId> ChangedTiles;
    std::vector<EntityId> GoneTiles;
};
