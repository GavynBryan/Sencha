#pragma once

#include "properties/PropertySource.h"

#include <math/geometry/3d/Aabb3d.h>
#include <physics/CollisionShape.h>

#include <string_view>
#include <vector>

// A collision shape as properties: its kind, then the lengths that kind has and its offset, in the metres it is
// authored in.
[[nodiscard]] std::vector<PropertyNode> CollisionShapeProperties(const CollisionShape& shape);
// One of those set. Another kind takes up the same room; Gone for a key that is none of them.
[[nodiscard]] PropertyEditResult SetCollisionShapeProperty(CollisionShape& shape, std::string_view key,
                                                           std::string_view value);

// A shape of this kind sized to `bounds`: a box fills them, a sphere reaches their widest half, a capsule stands in
// them upright.
[[nodiscard]] CollisionShape CollisionShapeIn(CollisionShapeType type, const Aabb3d& bounds);
