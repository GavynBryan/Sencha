#pragma once

#include <math/Quat.h>

#include <numbers>

// A direction as a turn about world up and then a tilt from level, in radians,
// as Quatf::FromPitchYawRoll(Pitch, Yaw, 0) points it.
struct AimAngles
{
    float Yaw = 0.0f;
    float Pitch = 0.0f;
};

struct PitchLimits
{
    float Min = -std::numbers::pi_v<float> / 2.0f;
    float Max = std::numbers::pi_v<float> / 2.0f;
};

struct TurnedAim
{
    AimAngles Aim;
    // At most half a turn, to within a rounding margin.
    float YawChange = 0.0f;
};

// `aim` pointing where `rotation` carries its direction. Past the limits the pitch
// stops there and the yaw is that of the carried up vector
// (docs/gameplay/relocation.md, "Aim").
[[nodiscard]] TurnedAim TurnAim(const AimAngles& aim, const Quatf& rotation, const PitchLimits& limits = {});

// What turns an aim going through an opening whose front faces `entryNormal` and that carries the world by
// `rotation`: `rotation` with as much of its tilt away from `up` taken out as the opening stands upright
// (docs/gameplay/relocation.md, "Aim").
[[nodiscard]] Quatf AimRotationThrough(const Quatf& rotation, const Vec3d& entryNormal, const Vec3d& up);

// The aim TurnAim carries back to `turned` by `rotation`, whole turns of yaw included.
[[nodiscard]] AimAngles AimBeforeTurn(const AimAngles& turned, const Quatf& rotation);
