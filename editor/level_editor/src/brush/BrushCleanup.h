#pragma once

#include "BrushMesh.h"

#include <math/geometry/3d/Transform3d.h>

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
    std::vector<std::uint32_t>      Buried;    // surfaces wholly covered by solids, kept whole
    std::vector<std::uint32_t>      Unsolved;  // pieces the solver could not settle: covered faces may be left in, each once
};

struct PlacedBrush
{
    const BrushMesh* Mesh = nullptr; // in its own frame
    Transform3f      ToWorld;
};

// How a face's material looks from either side.
struct FaceSight
{
    bool Opaque = false;
    bool DoubleSided = true;

    bool operator==(const FaceSight&) const = default;
};

// Which pieces clean together. A piece cleans with the pieces of its own
// group; one whose group trims against Main also fits itself to Main, one way:
// Main never takes anything from it, and no other group ever touches it.
inline constexpr std::uint32_t kMainCleanupGroup = 0;
struct CleanupMembership
{
    std::uint32_t Group = kMainCleanupGroup;
    bool          TrimsAgainstMain = false;

    bool operator==(const CleanupMembership&) const = default;
};

// Whether a piece of `piece` loses faces to, or takes positions from, a piece of `from`.
[[nodiscard]] constexpr bool CleansAgainst(CleanupMembership piece, CleanupMembership from)
{
    return piece.Group == from.Group || (piece.TrimsAgainstMain && from.Group == kMainCleanupGroup);
}

// What a piece's world mesh does not say. Off the grid only a brush's own
// frame holds its faces flat and flush to the bit, so cuts are made there.
struct HiddenFacePiece
{
    PlacedBrush            Placed; // what the world mesh was placed from, face for face
    std::vector<FaceSight> Sight;  // per face
    CleanupMembership      Cleanup;
};

// (a) Removes what cannot be seen of every piece. A solid is a closed piece
// enclosing its volume outward with every face opaque; it is filled. A piece
// that encloses nothing outward (a room, sealed or not, or a loose face) is a
// surface, seen only from the side it faces. Any other piece, such as a glass
// block, keeps every face and hides nothing.
//  - Solids joined by touching bounds are united, and keep what survives.
//  - A surface loses what a solid covers of its front. One that would lose
//    every face keeps them all and is reported in Buried. A double-sided face
//    is never cut.
//  - A solid loses what lies flush against the front of an opaque surface face.
// All of it only among pieces that clean against each other (CleansAgainst):
// solids unite within one group, and a group trimming against Main loses
// what Main's solids cover of it.
// A face that survives whole keeps its loop. `pieces` are in world space.
[[nodiscard]] HiddenFacesResult RemoveHiddenFaces(std::span<BrushMesh> pieces, std::span<const HiddenFacePiece> facts,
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
// Positions written are always bit copies of one canonical vertex, the nearest
// of an earlier piece, and no two of a piece's vertices take the same one;
// nothing is averaged and nothing welds. An inserted
// vertex is collinear in its face, so tessellate with collinear vertices kept.
// A piece takes positions and vertices only from pieces it cleans against
// (`groups`, per piece; all Main when empty). Per piece, 1 when it changed.
//
// Complexity: points sit in a uniform hash grid of kTJunctionCell cells. The
// snap visits at most eight cells per vertex; each edge walks the cells along
// it, so the whole pass is O(V + sum over edges of (length / cell + points in
// the cells visited)).
inline constexpr float kTJunctionCell = 1.0f;
[[nodiscard]] std::vector<std::uint8_t> ResolveTJunctions(std::span<BrushMesh> pieces,
                                                          std::span<const CleanupMembership> groups = {},
                                                          float tolerance = kTJunctionTolerance);
