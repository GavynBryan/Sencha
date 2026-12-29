#pragma once

#include <math/Quat.h>
#include <math/Vec.h>

#include <numbers>

// A direction as a turn about +Y and then a tilt from level, in radians, as Quatf::FromPitchYawRoll(Pitch, Yaw, 0)
// points it. An entity's is in its own gravity frame, and so is every rotation that turns it.
struct AimAngles
{
    float Yaw = 0.0f;
    float Pitch = 0.0f;
};

// The same turn, in (-half a turn, half a turn] to within a rounding margin that counts an exact half turn as positive.
[[nodiscard]] float ShorterWayRound(float radians);

// The aim that points along `direction`, of any length but zero.
[[nodiscard]] AimAngles AimAlong(const Vec3d& direction);

// `from` turned towards `to`, its yaw the shorter way round, by at most `most` radians of each. The yaw counts on from
// `from` and is not folded into one turn.
[[nodiscard]] AimAngles StepAim(const AimAngles& from, const AimAngles& to, float most);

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
// `rotation`, by how upright the opening stands, with the exit's roll about its front taken out before its lean
// (docs/gameplay/relocation.md, "What turns an aim through a link"). All of it is in the world; `up` is the walker's.
[[nodiscard]] Quatf AimRotationThrough(const Quatf& rotation, const Vec3d& entryNormal, const Vec3d& up);

// The aim TurnAim carries back to `turned` by `rotation`, whole turns of yaw included.
[[nodiscard]] AimAngles AimBeforeTurn(const AimAngles& turned, const Quatf& rotation);
