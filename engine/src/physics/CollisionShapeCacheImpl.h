#pragma once

// Internal Jolt-side completion of CollisionShapeCache's PIMPL. Holds the loaded
// shapes; handle.Value - 1 indexes (0 is the invalid handle).

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/Shape/Shape.h>

#include <vector>

#include <physics/CollisionShape.h>

struct CollisionShapeCacheImpl
{
    // A released slot holds null until it is reused.
    std::vector<JPH::ShapeRefC> Shapes;
    std::vector<uint32_t> Free;

    [[nodiscard]] JPH::ShapeRefC Resolve(CollisionShapeHandle handle) const
    {
        if (handle.Value == 0 || handle.Value > Shapes.size())
            return JPH::ShapeRefC();
        return Shapes[handle.Value - 1];
    }

    [[nodiscard]] CollisionShapeHandle Add(JPH::ShapeRefC shape)
    {
        if (Free.empty())
        {
            Shapes.push_back(std::move(shape));
            return CollisionShapeHandle{ static_cast<uint32_t>(Shapes.size()) };
        }
        const uint32_t slot = Free.back();
        Free.pop_back();
        Shapes[slot] = std::move(shape);
        return CollisionShapeHandle{ slot + 1 };
    }
};
