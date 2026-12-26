#pragma once

#include "handles/HandleShapes.h"
#include "render/EditorLineSegment.h"

#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/CollisionShape.h>
#include <render/ColoredVertex.h>

#include <functional>
#include <string>
#include <vector>

// A collision shape where the world holds it: grown by the scale of the frame
// it is authored in, at that frame's place and turn.
struct PlacedCollisionShape
{
    CollisionShape Shape;
    Vec3d Centre;
    Quatf Turn;
};
[[nodiscard]] PlacedCollisionShape PlaceCollisionShape(const CollisionShape& authored, const Transform3f& frame);

void AppendCollisionShapeEdges(std::vector<EditorLineSegment>& lines, const PlacedCollisionShape& placed,
                               const Vec4& colour, float widthPx);
void AppendCollisionShapeFill(std::vector<ColoredVertex>& triangles, const PlacedCollisionShape& placed,
                              const Vec3d& eye, const Vec4& colour);

// One length of a shape on offer: where it stands, and the shape to author for
// a value of it, in metres of the world.
struct PlacedShapeHandle
{
    std::string Key;
    std::string Label;
    HandleShape Shape;
    std::function<CollisionShape(const CollisionShape& before, float metres)> Reshape;
};

// A sphere's radius; a capsule's two ends and radius, its height kept until the
// radius outgrows it; a box's six faces. The end or face across from the one
// moved stays where it is. None in a frame flat along any axis.
[[nodiscard]] std::vector<PlacedShapeHandle> CollisionShapeHandles(const CollisionShape& authored,
                                                                   const Transform3f& frame);

// `radius` in metres of the world, for a shape authored in a frame of this scale.
// A capsule keeps its height until the radius outgrows it.
[[nodiscard]] CollisionShape WithPlacedRadius(CollisionShape authored, const Vec3d& scale, float radius);
