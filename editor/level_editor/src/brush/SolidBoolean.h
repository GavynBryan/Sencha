#pragma once

#include "BrushMesh.h"

#include <math/Vec.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

// Volume booleans on closed brush solids: the one place a solid boolean is
// computed, behind which the solver stays (cmake/CheckSolidBooleanIsolation.cmake).
// Inputs and outputs are plain values in one shared frame chosen by the caller;
// nothing here knows about pieces, entities or the cook.

// A closed brush mesh placed in the shared frame: Positions holds one point per
// mesh vertex, so the mesh's loops index it. An Inward mesh (an Inner brush)
// stands for the volume its faces enclose, as if they pointed outward.
struct SolidInput
{
    const BrushMesh*        Mesh = nullptr;
    std::span<const Vec3dd> Positions;
    bool                    Inward = false;
};

// The boundary of a result as triangles in the shared frame. Each triangle lies
// on one face of one input and says which; a face an input contributed from
// behind (a subtraction's cut surface) is still that input's face.
struct SolidTriangles
{
    std::vector<Vec3dd>                       Positions;
    std::vector<std::array<std::uint32_t, 3>> Triangles;
    std::vector<std::uint32_t>                Input; // per triangle: index into the inputs as given
    std::vector<std::uint32_t>                Face;  // per triangle: that input mesh's face
};

enum class SolidBooleanStatus : std::uint8_t
{
    Ok,
    NotClosed,  // an input is not a closed, consistently wound solid
    NoVolume,   // an input encloses no volume, or encloses it inside out
    Rejected,   // the solver refused the operation
    OverBudget, // the inputs triangulate to more triangles than the caller allows
};

struct SolidBooleanResult
{
    SolidBooleanStatus Status = SolidBooleanStatus::Ok;
    std::uint32_t      FailedInput = 0; // which input, when Status is NotClosed or NoVolume
    SolidTriangles     Boundary;
};

// The union of `united` minus the union of `removed`. Inputs are numbered
// `united` first, then `removed`, each in order; every boundary triangle faces
// out of the result, an Inward input's included. Deterministic: the same
// inputs give the same triangles, bit for bit. Vertices away from every change
// keep their exact bits.
[[nodiscard]] SolidBooleanResult CombineSolids(std::span<const SolidInput> united, std::span<const SolidInput> removed,
                                               std::uint64_t maxTriangles);
