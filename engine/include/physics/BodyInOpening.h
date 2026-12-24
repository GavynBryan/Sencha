#pragma once

#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsTypes.h>

#include <optional>

// Where what goes into an aperture comes out, and how it is carried there.
struct ApertureExit
{
    ApertureFrame Frame{};
    Transform3f Mapping{};
};

struct KeyedAperture
{
    LocalCollisionKey Key{};
    ApertureFrame Frame{};
    // None while the link waits on its far zone, or where nobody asks.
    std::optional<ApertureExit> Exit{};
};

// A body that stands in the opening of one end of a link, or may come to in the next step.
struct BodyInOpening
{
    PhysicsBodyId Body{};
    LocalCollisionKey At{};
    ApertureFrame Entry{};
    ApertureExit Exit{};
};

// Whether a character that reaches into the far end, its middle still in front of it, may touch what has these
// `bounds` at this end.
[[nodiscard]] inline bool MayBeMetThrough(const ApertureFrame& entry, const Aabb3d& bounds)
{
    return BoxTouchesAperture(entry, bounds, LocalCollisionSets::ReachMargin, ApertureTolerance::RectangleEdge);
}
