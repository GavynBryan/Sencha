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
    inline constexpr float kHallDoorAlongX = 40.0f;

    inline Vec3d HallDoorBeside(const Vec3d& place) { return place + Vec3d(kHallDoorAlongX, 0.0f, 0.0f); }

    // Not a round number on any axis, so that it rounds; another `variant` rounds another way, except at the origin.
    inline Vec3d PlaceOut(float metres, int variant)
    {
        if (metres == 0.0f)
            return Vec3d::Zero();
        const float step = static_cast<float>(variant);
        return Vec3d(metres + 0.137f + 0.0731f * step, metres * 0.5f + 0.291f + 0.0517f * step,
                     -metres + 0.553f - 0.0917f * step);
    }

    // How many variants of a place at `metres` differ from each other.
    inline int VariantsAt(float metres, int count) { return metres == 0.0f ? 1 : count; }

    // From one stored position to another, with no rounding of its own.
    struct Displacement
    {
        double X = 0.0;
        double Y = 0.0;
        double Z = 0.0;

        [[nodiscard]] double DistanceTo(const Displacement& other) const
        {
            return std::hypot(X - other.X, Y - other.Y, Z - other.Z);
        }
    };

    inline Displacement DisplacementFrom(const Vec3d& from, const Vec3d& to)
    {
        return { static_cast<double>(to.X) - from.X, static_cast<double>(to.Y) - from.Y,
                 static_cast<double>(to.Z) - from.Z };
    }

    inline Quatf TurnedDegrees(float yaw, float pitch, float roll = 0.0f)
    {
        return Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(yaw)) * Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(pitch))
            * Quatf::FromAxisAngle(Vec3d::Forward(), ToRadians(roll));
    }

    // How a link's two ends face.
    struct Facing
    {
        const char* Name;
        Quatf RoomRotation;
        Quatf HallRotation;

        friend void PrintTo(const Facing& facing, std::ostream* stream) { *stream << facing.Name; }
    };

    inline const std::array<Facing, 6>& Facings()
    {
        static const std::array<Facing, 6> facings{ {
            { "WallToWall", TurnedDegrees(0, 0), TurnedDegrees(90, 0) },
            { "FloorToWall", TurnedDegrees(0, 90), TurnedDegrees(90, 0) },
            { "WallToFloor", TurnedDegrees(0, 0), TurnedDegrees(0, 90) },
            { "FloorToFloor", TurnedDegrees(0, 90), TurnedDegrees(0, 90) },
            { "FloorToCeiling", TurnedDegrees(0, 90), TurnedDegrees(0, -90) },
            { "Tilted", TurnedDegrees(30, 30), TurnedDegrees(-50, -30, 30) },
        } };
        return facings;
    }
}
