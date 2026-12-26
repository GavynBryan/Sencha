#pragma once

#include "BrushMesh.h"
#include "CarveSurround.h"

#include <math/Vec.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// A planar region given by its boundary rings, turned into the simple faces a
// BrushMesh can hold. Shared by every operation that ends with a region in a
// plane rather than with face loops: a clip's caps, a solid boolean's faces.

// A ring point in the plane's 2D frame. Vertex names the mesh vertex it stands
// for; kNoSource marks a point a bridge minted, which has no vertex yet.
struct RegionCorner
{
    std::uint32_t Vertex = kNoSource;
    Vec2d         Position;
};

// The region's simple counter-clockwise pieces. Rings may come in either
// winding: nesting decides, so a ring inside an odd number of others is a hole
// of the innermost ring containing it. Holes are bridged by
// SurroundPolygonsWithHoles. A piece's corner takes the Vertex of the ring
// corner within `weld` of it, so pre-existing vertices are kept exactly.
// nullopt when a hole cannot be bridged.
[[nodiscard]] std::optional<std::vector<std::vector<RegionCorner>>> SimpleRegionPieces(
    std::span<const std::vector<RegionCorner>> rings, float tolerance, float weld);

// Splits every face edge that passes through `vertex` without ending there, by
// `vertex` itself, so a vertex minted on an edge is shared by the face whose
// edge that is rather than left as a T-junction.
void InsertOnCollinearEdges(BrushMesh& mesh, std::uint32_t vertex, float tolerance);
