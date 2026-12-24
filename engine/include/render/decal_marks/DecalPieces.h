#pragma once

#include <assets/static_mesh/StaticMeshVertex.h>
#include <math/geometry/3d/Aabb3d.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

struct DecalGeometry;

// Part of a decal, small enough for one slot. Its indices count from its own first vertex.
struct DecalPiece
{
    std::vector<StaticMeshVertex> Vertices;
    std::vector<std::uint32_t> Indices;
    Aabb3d Bounds = Aabb3d::Empty();
};

// The decal cut up to fit slots, or none when that takes more than `mostPieces`. Corners equal bit for bit are
// shared within a piece, as those of neighbouring triangles are.
[[nodiscard]] std::optional<std::vector<DecalPiece>> CutIntoPieces(const DecalGeometry& decal, std::size_t mostPieces);
