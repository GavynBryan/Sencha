#pragma once

#include "BrushMesh.h"

#include <cstdint>
#include <span>
#include <vector>

// Compile-time cleanup of a zone's brushwork: pure functions over its pieces,
// each a BrushMesh already placed in world space, given in a stable order
// (entity, then piece). The cook runs them on its own copies after cuts and
// before charts and tessellation, in this order: hidden faces, merge,
// T-junctions. Nothing here knows about entities, materials on disk or the
// cook. (docs/plans/brush-subtract-and-cook-cleanup.md, section 7)

// Two pieces whose faces lie in one plane, face the same way and overlap, with
// different materials: the union keeps one of them, which is arbitrary, so it
// is a mapper error to report rather than settle.
struct HiddenFaceConflict
{
    std::uint32_t Piece = 0;
    std::uint32_t Other = 0;
};

struct HiddenFacesResult
{
    std::vector<std::uint8_t>       Changed;   // per piece: 1 when it lost any surface
    std::vector<HiddenFaceConflict> Conflicts; // each pair once, lower piece first
    std::vector<std::uint32_t>      Unsolved;  // occluders the solver could not settle; they keep every face
};

// (a) Removes every face, or part of a face, of an occluder that lies inside
// another occluder or pressed flush against one. An occluder is a closed piece
// enclosing its volume outward (not a room) whose `opaque` entry is non-zero:
// the caller's judgement that every face's material is fully opaque. Any other
// piece keeps every face and hides nothing. Occluders are united an island at
// a time, an island being those joined by touching bounds, and each piece is
// handed back the faces that survive: a face that survives whole keeps its loop
// as it was, a face that survives in part is rebuilt from the union.
[[nodiscard]] HiddenFacesResult RemoveHiddenFaces(std::span<BrushMesh> pieces, std::span<const std::uint8_t> opaque,
                                                  std::uint64_t maxTriangles);

// (c) Within one piece: merges two faces sharing an edge when they lie in one
// plane and draw alike (FacesDrawAlike: the same material and exactly the same
// UV projection), then drops a vertex that every face using it passes straight
// through (BrushOps::DropStraightVertex). Each face in order takes in its
// neighbours outwards, across one edge or a run of them, for as long as the two
// stay one simple outline, so the result is deterministic and a face costs
// about its own size to take in. True when the mesh changed.
bool MergeRedundantFaces(BrushMesh& mesh);

// The brush weld tolerance: closer than this, two points are one point.
inline constexpr float kTJunctionTolerance = 1e-4f;

// (b) Across every piece, open ones included: a vertex within `tolerance` of
// another piece's vertex takes that vertex's position bits, and a vertex lying
// on an edge, away from its ends, is inserted into every face using that edge.
// Positions written are always bit copies of one canonical vertex, the first
// in (piece, vertex) order; nothing is averaged and nothing welds. An inserted
// vertex is collinear in its face, so tessellate with collinear vertices kept.
// Per piece, 1 when it changed.
//
// Complexity: points sit in a uniform hash grid of kTJunctionCell cells. The
// snap visits at most eight cells per vertex; each edge walks the cells along
// it, so the whole pass is O(V + sum over edges of (length / cell + points in
// the cells visited)).
inline constexpr float kTJunctionCell = 1.0f;
[[nodiscard]] std::vector<std::uint8_t> ResolveTJunctions(std::span<BrushMesh> pieces,
                                                          float tolerance = kTJunctionTolerance);
