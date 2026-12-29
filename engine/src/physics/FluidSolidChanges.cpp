#include <physics/FluidSolidChanges.h>

#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/FluidSolidShape.h>

#include <algorithm>

void FluidSolidChanges::Find(const World& world, const StoragePartitionSet& partitions)
{
    ChangedTiles.clear();
    GoneTiles.clear();
    if (!world.IsRegistered<FluidSolidTile>() || !world.IsRegistered<FluidSolid>())
        return;
    std::erase_if(Seen, [&](const SeenTile& seen) {
        const bool gone = !world.IsAlive(seen.Tile) || !world.HasComponent<FluidSolidTile>(seen.Tile);
        if (gone)
            GoneTiles.push_back(seen.Tile);
        return gone;
    });
    Tiles.In(world).ForEachChunkIn(partitions, [&](auto& view) {
        const auto tiles = view.template Read<FluidSolidTile>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
        {
            const EntityId tile = view.Entity(row);
            const auto seen = std::ranges::find(Seen, tile, &SeenTile::Tile);
            if (seen != Seen.end() && seen->Corners == tiles[row].Corners)
                continue;
            const SeenTile now{ .Tile = tile, .Corners = tiles[row].Corners, .Outline = FluidSolidOutline(tiles[row]) };
            if (seen == Seen.end() || seen->Outline != now.Outline)
                ChangedTiles.push_back(tile);
            if (seen != Seen.end())
                *seen = now;
            else
                Seen.push_back(now);
        }
    });
}
