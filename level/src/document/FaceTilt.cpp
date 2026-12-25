#include "document/FaceTilt.h"

#include <cmath>

FaceTilt TiltOf(const Vec3d& normal)
{
    if (std::abs(normal.Y) <= kLinkFaceLean)
        return FaceTilt::Upright;
    return std::hypot(normal.X, normal.Z) <= kLinkFaceLean ? FaceTilt::FloorOrCeiling : FaceTilt::Sloped;
}
