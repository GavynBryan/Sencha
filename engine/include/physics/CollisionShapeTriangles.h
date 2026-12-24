#pragma once

#include <math/Vec.h>
#include <physics/CollisionShape.h>

#include <vector>

// Adds the shape's surface as triangles in its body's frame, three vertices each, wound counter-clockwise seen
// from outside like cooked brush faces. Spheres and capsules are coarse hulls that keep to the shape's extent.
void AppendShapeTriangles(const CollisionShape& shape, std::vector<Vec3d>& vertices);
