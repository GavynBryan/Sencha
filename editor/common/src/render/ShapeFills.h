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
// The dome its rim is the edge of: everywhere the end of a line that leans within it may be. Both sides of it.
void AppendConeMouthFill(std::vector<ColoredVertex>& triangles, const WireCone& cone, const Vec4& colour);
