#pragma once

#include <math/Quat.h>
#include <math/geometry/3d/WireShapes.h>
#include <render/ColoredVertex.h>

#include <vector>

// World-space triangles for EditorFillPipeline, laid out as LineShapes lays out the edges of the same shapes. Of a
// solid only what faces `eye`, brighter toward its rim, so one see-through layer still reads as round.

// With no height, a sphere.
void AppendCapsuleFill(std::vector<ColoredVertex>& triangles, const Vec3d& centre, const Quatf& turn, float radius,
                       float halfHeight, const Vec3d& eye, const Vec4& colour);
void AppendBoxFill(std::vector<ColoredVertex>& triangles, const Vec3d& centre, const Quatf& turn, const Vec3d& half,
                   const Vec3d& eye, const Vec4& colour);

// From the middle of `circle` to its rim, round it from `from` to `to` in radians.
void AppendSectorFill(std::vector<ColoredVertex>& triangles, const WireCircle& circle, float from, float to,
                      const Vec4& colour);
// From `apex` to all of `rim`, both sides of it.
void AppendConeFill(std::vector<ColoredVertex>& triangles, const Vec3d& apex, const WireCircle& rim,
                    const Vec4& colour);
