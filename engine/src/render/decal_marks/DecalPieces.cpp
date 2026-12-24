#include <render/decal_marks/DecalPieces.h>

#include <render/DecalClip.h>
#include <render/decal_marks/DecalSlotPool.h>

#include <algorithm>
#include <cstring>
#include <span>

namespace
{
// Where the piece holds this corner; its vertex count when it does not.
std::size_t FindCorner(const DecalPiece& piece, const StaticMeshVertex& corner)
{
    const auto found = std::ranges::find_if(piece.Vertices, [&](const StaticMeshVertex& held) {
        return std::memcmp(&held, &corner, sizeof(corner)) == 0;
    });
    return static_cast<std::size_t>(found - piece.Vertices.begin());
}

bool HasRoomForTriangle(const DecalPiece& piece, const DecalGeometry& decal, std::span<const std::uint32_t> triangle)
{
    const auto newCorners = std::ranges::count_if(triangle, [&](std::uint32_t index) {
        return FindCorner(piece, decal.Vertices[index]) == piece.Vertices.size();
    });
    return piece.Vertices.size() + static_cast<std::size_t>(newCorners) <= kDecalSlotVertices
        && piece.Indices.size() + triangle.size() <= kDecalSlotIndices;
}

void AppendTriangle(DecalPiece& piece, const DecalGeometry& decal, std::span<const std::uint32_t> triangle)
{
    for (const std::uint32_t index : triangle)
    {
        const StaticMeshVertex& corner = decal.Vertices[index];
        const std::size_t place = FindCorner(piece, corner);
        if (place == piece.Vertices.size())
            piece.Vertices.push_back(corner);
        piece.Indices.push_back(static_cast<std::uint32_t>(place));
        piece.Bounds.ExpandToInclude(corner.Position);
    }
}
} // namespace

std::optional<std::vector<DecalPiece>> CutIntoPieces(const DecalGeometry& decal, std::size_t mostPieces)
{
    std::vector<DecalPiece> pieces;
    const std::span<const std::uint32_t> indices = decal.Indices;
    for (std::size_t first = 0; first < indices.size(); first += 3)
    {
        const std::span<const std::uint32_t> triangle = indices.subspan(first, 3);
        if (pieces.empty() || !HasRoomForTriangle(pieces.back(), decal, triangle))
        {
            if (pieces.size() == mostPieces)
                return std::nullopt;
            pieces.emplace_back();
        }
        AppendTriangle(pieces.back(), decal, triangle);
    }
    return pieces;
}
