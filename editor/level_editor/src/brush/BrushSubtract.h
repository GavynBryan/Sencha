#pragma once

#include "BrushEvaluation.h"
#include "BrushMesh.h"
#include "SolidBoolean.h"

#include <math/geometry/3d/Transform3d.h>

#include <cstdint>
#include <span>

// One brush solid with a set of cutter solids subtracted: the kernel behind the
// Subtract modifier. Pure: values in, values out, no scene. Every mesh stands
// for the volume its faces enclose, so an Inner brush (faces inward) is a room
// of air and its solid is everything outside it. An open target (a lone face,
// or a brush with a face separated) has no inside: each of its faces loses
// what lies inside a cutter, or flush against it from behind.
// (docs/plans/brush-subtract-and-cook-cleanup.md, section 4)

struct SubtractCutter
{
    const BrushMesh* Mesh = nullptr; // in its own frame
    Transform3f      ToWorld;
    // Takes part by its faces alone, whether or not it has an inside: each one
    // lying flush against a face of the target and facing away from it removes
    // what it covers of that face and nothing else. An open brush beside a room
    // being opened is one. A closed solid ignores it.
    bool             Flush = false;
    // Where a face of a room and one of this cutter's share a plane and face
    // the same way, whether the cutter draws what they share, so the room loses
    // it. Of two rooms opening each other, exactly one is told so.
    bool             DrawsShared = false;
};

struct BrushSubtractResult
{
    // Rejected also when the cut boundary cannot be rebuilt as brush faces.
    SolidBooleanStatus  Status = SolidBooleanStatus::Ok;
    std::uint32_t       FailedInput = 0; // 0 the target, c + 1 cutter c; for NotClosed and NoVolume
    // Per cutter: 1 when it took anything away from the target. A cutter that
    // misses it takes nothing; one that only touches it takes nothing from a
    // solid, but opens a room, whose walls it touches.
    std::vector<std::uint8_t> Removes;
    // The target with the cutters removed, in the target's own frame: empty
    // when they remove all of it, the target itself when they remove nothing.
    // Only meaningful when Status is Ok.
    BrushMesh           Mesh;
    // Result element -> target element. A face a cutter made (a reveal) and a
    // vertex a cut made map to kBrushNoElement.
    BrushElementMap     ToSource;
};

// Coordinates of a cutter within this distance of a coordinate the target has
// on the same axis are snapped onto it, so a cutter turned by a quarter turn
// still lies flush where it was meant to; cutters this close to each other
// share one value the same way, whatever order they come in. The brush weld
// tolerance.
inline constexpr double kSubtractSnap = 1e-4;

// Faces that survive keep their material verbatim, so their texture does not
// move. A solid target gains reveals: each takes the material of the cutter
// face it lies on, seen from behind; an unpainted cutter face gives it the
// material of the target's largest face, projected world-aligned at that
// face's scale. A room gains none: the cutters' faces are theirs to draw.
[[nodiscard]] BrushSubtractResult SubtractFromBrush(const BrushMesh& target, const Transform3f& targetToWorld,
                                                    std::span<const SubtractCutter> cutters,
                                                    std::uint64_t maxTriangles);
