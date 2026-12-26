#pragma once

#include "FaceMaterial.h"

#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Transform3d.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

//=============================================================================
// BrushMesh — the authored brush geometry: an orientable polygon mesh, closed
// for a solid and open for a surface such as a wall brush, stored as indexed
// face-vertex. Faces are polygons (a box is 6 quads, not 12
// tris); triangulation happens only at render/cook time. Non-convex allowed.
// (docs/plans/sencha-level-editor/03-brush-representation.md §2.1)
//=============================================================================

struct BrushVertex
{
    Vec3d Position; // local space; UVs are per-face and live in texturing (04-)
};

struct BrushFace
{
    std::vector<std::uint32_t> Loop{};    // CCW vertex indices, outward-facing (>=3)
    Vec3d                      Normal = {}; // cached; recomputed on edit (Newell)
    FaceMaterial               Material{}; // per-face texturing; survives edits (04-)
};

struct BrushMesh
{
    std::vector<BrushVertex> Vertices;
    std::vector<BrushFace>   Faces;
    // Undirected edges shaded smooth: tessellation averages the vertex normal
    // across the two faces meeting at a soft edge instead of the default hard
    // (per-face) normal. Stored as canonical (min, max) vertex pairs; edges
    // absent from the list are hard. Repair remaps and prunes the pairs, so
    // membership survives welds and vertex compaction.
    std::vector<std::array<std::uint32_t, 2>> SoftEdges;
};

// Canonical (min, max) form for SoftEdges membership.
[[nodiscard]] inline std::array<std::uint32_t, 2> BrushSoftEdgeKey(std::uint32_t a, std::uint32_t b)
{
    return a < b ? std::array<std::uint32_t, 2>{ a, b } : std::array<std::uint32_t, 2>{ b, a };
}

// Whether the undirected edge (a, b) is marked soft.
[[nodiscard]] bool BrushEdgeIsSoft(const BrushMesh& mesh, std::uint32_t a, std::uint32_t b);

// Add or remove the undirected edge (a, b) from the soft set (idempotent).
void BrushSetEdgeSoft(BrushMesh& mesh, std::uint32_t a, std::uint32_t b, bool soft);

// Rewrite the soft mark on (a, b) onto the two halves a split at `middle`
// produced. A vertex inserted on a smooth edge must leave both halves smooth,
// or the shading breaks along a seam the user never asked for. Every operation
// that splits an edge owes this call.
void BrushSplitSoftEdge(BrushMesh& mesh, std::uint32_t a, std::uint32_t b, std::uint32_t middle);

// Newell's vector of a face's loop: along the CCW normal, with length twice the
// face's area. Zero for a degenerate loop.
[[nodiscard]] Vec3dd BrushFaceNewellVector(const BrushMesh& mesh, const BrushFace& face);
// The same, of the face's positions moved by `transform`.
[[nodiscard]] Vec3dd BrushFaceNewellVector(const BrushMesh& mesh, const BrushFace& face, const Transform3f& transform);
// The same, of a closed loop of points.
[[nodiscard]] Vec3dd PolygonNewellVector(std::span<const Vec3d> points);

// Whether every undirected edge is shared by exactly two faces: a mesh with an
// inside. A brush with a face separated off, or a lone face, is open.
[[nodiscard]] bool BrushIsClosed(const BrushMesh& mesh);

// The volume a closed mesh encloses by the divergence theorem: positive when
// its faces point outward, negative for an Inner brush (faces inward).
[[nodiscard]] double BrushSignedVolume(const BrushMesh& mesh);
// The same, with vertex v at positions[v]: a placed copy of the mesh.
[[nodiscard]] double BrushSignedVolume(const BrushMesh& mesh, std::span<const Vec3dd> positions);

// BrushFaceNewellVector normalized, or {0,0,0} for a degenerate loop.
[[nodiscard]] Vec3d BrushComputeFaceNormal(const BrushMesh& mesh, const BrushFace& face);

// Average of a face's loop vertex positions.
[[nodiscard]] Vec3d BrushFaceCentroid(const BrushMesh& mesh, const BrushFace& face);

// Whether two faces that share an edge lie in the same plane: the surface
// continues across that edge rather than bending. Judged on the normals alone,
// so it is only meaningful for edge-sharing faces. This is the one criterion
// the carves use to tell a seam from a rim.
[[nodiscard]] bool BrushFacesCoplanar(const BrushMesh& mesh, std::uint32_t a, std::uint32_t b);

// The mesh split into its edge-connected shells, each with its own compacted
// vertex list. Adjacency is by shared vertex indices, so weld first when the
// mesh may carry coincident duplicates. One entry for a connected mesh.
[[nodiscard]] std::vector<BrushMesh> BrushConnectedComponents(const BrushMesh& mesh);

// Average of all vertex positions (mesh "center" for outward-orientation tests).
[[nodiscard]] Vec3d BrushMeshCentroid(const BrushMesh& mesh);

// Axis-aligned bounds over all vertices.
[[nodiscard]] Aabb3d BrushComputeBounds(const BrushMesh& mesh);

// Content digests, in-process only and never serialized. Geometry covers what
// shapes topology and tessellation positions: vertex positions, face loops,
// soft edges. Material covers what shapes appearance only: each face's
// material and UV projection. The full signature folds both; two meshes with
// equal full signatures bake to the same geometry, which is what a residency
// cache keys on across frames where the meshes themselves are minted anew.
[[nodiscard]] std::uint64_t BrushGeometrySignature(const BrushMesh& mesh);
[[nodiscard]] std::uint64_t BrushMaterialSignature(const BrushMesh& mesh);
[[nodiscard]] std::uint64_t BrushMeshSignature(const BrushMesh& mesh);

// The mesh's undirected edges as canonical (min, max) vertex pairs, sorted:
// the one enumeration every edge index in the editor refers to (element refs,
// soft-edge marks, wireframes). Built from the face loops without a
// half-edge structure.
[[nodiscard]] std::vector<std::array<std::uint32_t, 2>> BrushEdgePairs(const BrushMesh& mesh);
