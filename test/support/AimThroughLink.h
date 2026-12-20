#pragma once

// What tests that turn aims through links share: a spread of aims, the yaw between two, and the
// rotation that turns an aim through a resolved link.

#include <math/Angle.h>
#include <math/geometry/3d/AimAngles.h>
#include <zone/ResolvedLinks.h>

#include <cmath>
#include <initializer_list>
#include <numbers>
#include <vector>

namespace aim_through_link
{
    inline float YawBetween(float a, float b) { return std::remainder(a - b, 2.0f * std::numbers::pi_v<float>); }

    // Each heading, in degrees, up to 30 degrees to a side of it, looking from far down to far up.
    inline std::vector<AimAngles> AimsAround(std::initializer_list<float> headings)
    {
        std::vector<AimAngles> aims;
        for (const float heading : headings)
            for (const float side : { -30.0f, -15.0f, 0.0f, 15.0f, 30.0f })
                for (float pitch = -60.0f; pitch <= 60.0f; pitch += 10.0f)
                    aims.push_back({ ToRadians(heading + side), ToRadians(pitch) });
        return aims;
    }

    inline Quatf AimRotationOf(const ResolvedLink& link, DockSide entered)
    {
        return AimRotationThrough(MappingFrom(link, entered).Rotation, EndOf(link, entered).Frame->Normal,
                                  Vec3d::Up());
    }
}
