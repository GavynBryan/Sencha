#pragma once

#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/CollisionShape.h>
#include <spatial/acoustic/AcousticEdge.h>
#include <spatial/acoustic/AcousticRoom.h>

#include <vector>

struct Collider;

// Where a designer overrules what was measured. Its owner clears it and adds every volume again each time.
class AcousticVolumes
{
public:
    void Clear();
    // Leaves out a collider that is no sensor or whose shape is a cooked mesh.
    void Add(const AcousticRoom& room, const Collider& collider, const Transform3f& place);
    void Add(const AcousticEdge& edge, const Collider& collider, const Transform3f& place);

    // The one that counts there: of the highest priority, and of those the smallest. Null outside all of them. Good
    // until the next change.
    [[nodiscard]] const AcousticRoom* RoomAt(const Vec3d& position) const;
    // What every edge with one of the two inside and the other outside takes, together.
    [[nodiscard]] float DecibelsBetween(const Vec3d& a, const Vec3d& b) const;

private:
    template <typename Component>
    struct Placed
    {
        Component Value;
        CollisionShape Shape; // at the entity's scale
        Vec3d Position;
        Quatf Turn;

        [[nodiscard]] bool Holds(const Vec3d& position) const;
    };

    template <typename Component>
    static void Place(std::vector<Placed<Component>>& into, const Component& component, const Collider& collider, const Transform3f& place);

    std::vector<Placed<AcousticRoom>> Rooms;
    std::vector<Placed<AcousticEdge>> Edges;
};
