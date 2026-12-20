#pragma once

struct Plane;
struct SourcedTriangles;

// Makes the floors that end on `plane` from either side one surface to the backend. Corners no farther
// than `onPlane` from it and `apart` from each other become one, and an edge along it is split wherever
// a triangle that carries its surface on has a corner. `apart` is well over what rounding leaves between
// two corners, or the sliver between them would stand out of the floor.
// An edge where the surface turns is left whole: it is an edge to the backend either way, and a corner
// along it would be one more thing for a character climbing over it to catch on. So is a triangle lying
// in the plane. Work is the triangles that reach the plane, squared.
void ShareCornersOnPlane(SourcedTriangles& triangles, const Plane& plane, float onPlane, float apart);
