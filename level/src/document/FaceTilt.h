#pragma once

#include <math/Vec.h>

#include <cstdint>

// How far a face may lean from vertical, or from horizontal, as a sine, and
// still count as upright, or as a floor or ceiling. An upright face's frame is
// stood exactly upright; every other face's lies in the face.
inline constexpr float kLinkFaceLean = 0.17f;

enum class FaceTilt : std::uint8_t
{
    Upright,
    Sloped,
    FloorOrCeiling,
};

// How the face whose unit normal is `normal` lies.
[[nodiscard]] FaceTilt TiltOf(const Vec3d& normal);
