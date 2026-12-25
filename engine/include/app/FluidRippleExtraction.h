#pragma once

#include <ecs/CachedQuery.h>
#include <physics/components/FluidSolidTile.h>
#include <physics/components/FluidVolume.h>
#include <render/StaticMeshComponent.h>
#include <world/transform/TransformComponents.h>

class RenderViewRecords;
class StaticMeshCache;
class StoragePartitionSet;
struct FluidRippleMap;

// Lays a FluidRippleMap out around the main view's eye: where it lies, the fluid surfaces on it, what stirred
// them and whether any view sees them. docs/physics/fluid-volumes.md, "What it shows of what moves in it".
class FluidRippleExtraction
{
public:
    // Once every view has its camera. Leaves the map cleared in a world where nothing has stirred a fluid.
    void Extract(World& world, const StoragePartitionSet& partitions, const StaticMeshCache& meshes,
                 const RenderViewRecords& views, FluidRippleMap& map);

private:
    CachedQuery<Query<Read<StaticMeshComponent>, Read<WorldTransform>, With<FluidVolume>>> Surfaces;
    CachedQuery<Query<Read<StaticMeshComponent>, Read<WorldTransform>, With<FluidSolidTile>>> Solids;
};
