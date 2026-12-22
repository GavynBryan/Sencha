#pragma once

#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsTypes.h>

// Where what goes into an aperture comes out, and how it is carried there.
struct ApertureExit
{
    ApertureFrame Frame{};
    Transform3f Mapping{};
};

// A body that stands in the opening of one end of a link, or may come to in the next step.
struct BodyInOpening
{
    PhysicsBodyId Body{};
    LocalCollisionKey At{};
    ApertureFrame Entry{};
    ApertureExit Exit{};
};
