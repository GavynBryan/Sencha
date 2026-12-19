#pragma once

// Places near and far from the world's origin, to run one thing at each and compare.

#include <math/Angle.h>
#include <math/Quat.h>
#include <math/Vec.h>

#include <array>
#include <cmath>
#include <ostream>

namespace far_places
{
    // Not a round number on any axis, so that it rounds; another `which` rounds another way.
    inline Vec3d PlaceOut(float metres, int which)
    {
        if (metres == 0.0f)
            return Vec3d::Zero();
        const float step = static_cast<float>(which);
        return Vec3d(metres + 0.137f + 0.0731f * step, metres * 0.5f + 0.291f + 0.0517f * step,
                     -metres + 0.553f - 0.0917f * step);
    }

    // From one stored position to another, with no rounding of its own.
    struct Offset
    {
        double X = 0.0;
        double Y = 0.0;
        double Z = 0.0;

        [[nodiscard]] double DistanceTo(const Offset& other) const
        {
            return std::hypot(X - other.X, Y - other.Y, Z - other.Z);
        }
    };

    inline Offset OffsetFrom(const Vec3d& from, const Vec3d& to)
    {
        return { static_cast<double>(to.X) - from.X, static_cast<double>(to.Y) - from.Y,
                 static_cast<double>(to.Z) - from.Z };
    }

    inline Quatf Turned(float yaw, float pitch, float roll = 0.0f)
    {
        return Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(yaw)) * Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(pitch))
            * Quatf::FromAxisAngle(Vec3d::Forward(), ToRadians(roll));
    }

    // How a link's two ends face.
    struct Facing
    {
        const char* Name;
        Quatf Room;
        Quatf Hall;

        friend void PrintTo(const Facing& facing, std::ostream* out) { *out << facing.Name; }
    };

    inline const std::array<Facing, 6>& Facings()
    {
        static const std::array<Facing, 6> facings{ {
            { "WallToWall", Turned(0, 0), Turned(90, 0) },
            { "FloorToWall", Turned(0, 90), Turned(90, 0) },
            { "WallToFloor", Turned(0, 0), Turned(0, 90) },
            { "FloorToFloor", Turned(0, 90), Turned(0, 90) },
            { "FloorToCeiling", Turned(0, 90), Turned(0, -90) },
            { "Tilted", Turned(30, 30), Turned(-50, -30, 30) },
        } };
        return facings;
    }
}
