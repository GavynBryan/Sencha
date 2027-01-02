#pragma once

#include <math/geometry/3d/ShortestTurn.h>

// Takes +Y onto the unit `direction`, and with it a shape whose long axis is +Y. Straight down turns about +X.
[[nodiscard]] inline Quatf ShortestTurnFromUp(const Vec3d& direction)
{
    return ShortestTurn(Vec3d::Up(), direction, Vec3d::Right());
}
