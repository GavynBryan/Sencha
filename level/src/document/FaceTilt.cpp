#include "document/FaceTilt.h"

#include <cmath>

FaceTilt TiltOf(const Vec3d& normal)
{
    if (std::abs(normal.Y) <= kFaceLean)
        return FaceTilt::Upright;
    return std::hypot(normal.X, normal.Z) <= kFaceLean ? FaceTilt::FloorOrCeiling : FaceTilt::Sloped;
}
