#pragma once

#include <ecs/CachedQuery.h>
#include <physics/components/Collider.h>
#include <spatial/acoustic/AcousticEdge.h>
#include <spatial/acoustic/AcousticRoom.h>
#include <world/transform/TransformComponents.h>

class World;
struct PostFixedContext;

// Keeps the AcousticZones of the World up to date with where its AcousticRooms and AcousticEdges are.
class AcousticVolumeSystem
{
public:
    void PostFixed(PostFixedContext& context);
    void Update(World& world);

private:
    CachedQuery<Query<Read<AcousticRoom>, Read<Collider>, Read<WorldTransform>>> RoomQuery;
    CachedQuery<Query<Read<AcousticEdge>, Read<Collider>, Read<WorldTransform>>> EdgeQuery;
};
