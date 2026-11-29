#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <cstdint>
#include <vector>

class World;

// A backend that keeps its own copy of where an entity is (a physics body, a
// character mover) and must be told when it is put somewhere new.
using PlacementMirrorFn = void (*)(void* context, World& world, EntityId entity, const Vec3d& position);

// A World resource.
class PlacementMirrors
{
public:
    void Register(void* context, PlacementMirrorFn mirror);
    void Mirror(World& world, EntityId entity, const Vec3d& position) const;

private:
    struct Entry
    {
        void* Context = nullptr;
        PlacementMirrorFn Fn = nullptr;
    };
    std::vector<Entry> Entries;
};

enum class PlacementOutcome : std::uint8_t
{
    Placed,
    Gone,
    // A child is placed by its parent.
    Parented,
    NoTransform,
};

// Puts a root at `position` without crossing what lies between: its transform,
// its presentation history, every registered mirror and a focus that follows it
// all move together (docs/zone/membership.md, "Placement"). Owner thread,
// outside any query.
PlacementOutcome PlaceEntity(World& world, EntityId root, const Vec3d& position);
