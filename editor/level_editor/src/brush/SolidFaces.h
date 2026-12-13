#pragma once

#include "BrushEvaluation.h" // kBrushNoElement
#include "BrushMesh.h"
#include "PointPool.h"
#include "SolidBoolean.h"

#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

// Turning a solid boolean's boundary back into brush faces. Shared by every
// operation that ends with a SolidTriangles result: the Subtract kernel, and
// the cook's hidden-face removal (BrushCleanup).

// Points of one region closer than this are one point: the weld a minted
// point pool uses, so a corner two regions mint is one vertex.
inline constexpr float kSolidFaceWeld = 1e-6f;

// The area of boundary triangle t.
[[nodiscard]] double SolidTriangleArea(const SolidTriangles& boundary, std::size_t t);

// The triangles of a boundary lying on one face of one input.
struct SolidFaceGroup
{
    std::uint32_t              Input = 0;
    std::uint32_t              Face = 0;
    std::vector<std::uint32_t> Triangles;
};

// The boundary's triangles grouped by (input, face), groups in the order their
// first triangle appears. Only triangles `keep(t)` accepts take part.
template <typename Keep>
[[nodiscard]] std::vector<SolidFaceGroup> GroupSolidFaces(const SolidTriangles& boundary, Keep keep)
{
    std::unordered_map<std::uint64_t, std::uint32_t> groupIndex;
    std::vector<SolidFaceGroup> groups;
    for (std::uint32_t t = 0; t < boundary.Triangles.size(); ++t)
    {
        if (!keep(t))
            continue;
        const std::uint64_t key = (std::uint64_t{ boundary.Input[t] } << 32) | boundary.Face[t];
        const auto [at, inserted] = groupIndex.emplace(key, static_cast<std::uint32_t>(groups.size()));
        if (inserted)
            groups.push_back(SolidFaceGroup{ boundary.Input[t], boundary.Face[t], {} });
        groups[at->second].Triangles.push_back(t);
    }
    return groups;
}

// One face group as brush faces. A point below boundary.Positions.size() is
// that boundary point; one at or above it is minted point (point - size) of
// the pool the region was built with: a point a hole's bridge made.
struct SolidFaceRegion
{
    Vec3dd                                  Normal; // unit; the group's triangles agree on it
    std::vector<std::vector<std::uint32_t>> Loops;  // the group's boundary loops, of boundary points
    std::vector<std::vector<std::uint32_t>> Pieces; // simple faces covering the region, counter-clockwise
};

// Empty Pieces when the group has no boundary loop. nullopt when a hole cannot
// be bridged into simple faces.
[[nodiscard]] std::optional<SolidFaceRegion> SolidFaceRegionOf(const SolidTriangles& boundary,
                                                               std::span<const std::uint32_t> triangles,
                                                               PointPool<Vec3d>& minted);

// Brush vertices for the points of regions, each made once on first use and
// appended to `out`. A boundary point whose position has the same bits as a
// vertex of `source` is recorded as that vertex in SourceOf; every other
// point, minted ones included, as kBrushNoElement.
class SolidFaceVertices
{
public:
    SolidFaceVertices(const SolidTriangles& boundary, const PointPool<Vec3d>& minted, const BrushMesh& source,
                      BrushMesh& out);

    [[nodiscard]] std::uint32_t Vertex(std::uint32_t point);

    // Per vertex of `out`: the source vertex it is, or kBrushNoElement.
    [[nodiscard]] const std::vector<std::uint32_t>& SourceOf() const { return SourceOf_; }
    // The vertices of `out` made for minted points.
    [[nodiscard]] std::vector<std::uint32_t> MintedVertices() const;

private:
    const SolidTriangles&                            Boundary_;
    const PointPool<Vec3d>&                          Minted_;
    const BrushMesh&                                 Source_;
    BrushMesh&                                       Out_;
    std::unordered_map<std::uint64_t, std::uint32_t> SourceAt_;
    std::vector<std::uint32_t>                       BoundaryVertex_;
    std::vector<std::uint32_t>                       MintedVertex_;
    std::vector<std::uint32_t>                       SourceOf_;
};

// Marks soft each edge of `out` that lies along a soft edge of `source`, within
// `tolerance`, on the faces of `out` that came from `source`: those whose
// faceSource entry is not kBrushNoElement. How a rebuilt mesh keeps the
// smoothing of the edges it split or re-made.
void CarrySoftEdges(const BrushMesh& source, BrushMesh& out, std::span<const std::uint32_t> faceSource,
                    float tolerance);
