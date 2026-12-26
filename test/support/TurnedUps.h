#pragma once

// The world turned under a character, or a character under the world: onto each wall, the ceiling and slopes.

#include <math/Quat.h>
#include <world/GravityFrame.h>

#include <string>
#include <vector>

struct TurnedUp
{
    std::string Name;
    Quatf Rotation;
};

inline Quatf TurnedByDegrees(float pitch, float yaw, float roll)
{
    return Quatf::FromPitchYawRollDegrees(Vec3d(pitch, yaw, roll));
}

// The gravity frame turned by `rotation`, as SetGravityFrame stores it.
inline GravityFrame GravityFrameTurnedBy(const Quatf& rotation) { return { CanonicalGravityFrame(rotation).value() }; }

inline std::vector<TurnedUp> TurnsOntoWallsAndCeiling()
{
    return { { "onto the wall behind", TurnedByDegrees(90.0f, 0.0f, 0.0f) },
             { "onto the wall in front", TurnedByDegrees(-90.0f, 0.0f, 0.0f) },
             { "onto the left wall", TurnedByDegrees(0.0f, 0.0f, -90.0f) },
             { "onto the right wall", TurnedByDegrees(0.0f, 0.0f, 90.0f) },
             { "onto the ceiling", TurnedByDegrees(180.0f, 0.0f, 0.0f) } };
}

inline std::vector<TurnedUp> TurnsOntoAnything()
{
    std::vector<TurnedUp> turns = TurnsOntoWallsAndCeiling();
    turns.push_back({ "onto the ceiling, turned", TurnedByDegrees(0.0f, 33.0f, 180.0f) });
    turns.push_back({ "onto a 45 degree slope", TurnedByDegrees(45.0f, 0.0f, 0.0f) });
    turns.push_back({ "onto no axis at all", TurnedByDegrees(37.0f, 71.0f, -112.0f) });
    return turns;
}
