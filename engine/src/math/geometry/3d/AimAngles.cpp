#include <math/geometry/3d/AimAngles.h>

#include <math/geometry/3d/Plane.h>
#include <math/geometry/3d/RigidMapping.h>

#include <algorithm>
#include <cmath>

namespace
{
    // Below this level length a direction is straight up or down and has no yaw of its own.
    constexpr float kLevelLengthOfNoYaw = 1.0e-6f;
    // How far past half a turn a change of yaw still counts as that way round, so that
    // rounding never picks the side of an exact half turn.
    constexpr float kHalfTurnSlack = 1.0e-3f;
    // How far past a limit a pitch still counts as at it, so that an aim held there
    // keeps its own yaw when rounding carries it over.
    constexpr float kAtLimitSlack = 1.0e-3f;

    // The turn the shorter way round, in (-half a turn + slack, half a turn + slack]: a half turn is always the
    // positive one.
    float ShorterWayRound(float turn)
    {
        return std::remainder(turn - kHalfTurnSlack, 2.0f * std::numbers::pi_v<float>) + kHalfTurnSlack;
    }

    float YawChangeTo(const Vec3d& heading, float yaw) { return ShorterWayRound(YawOfDirection(heading) - yaw); }

    // The level direction a face looks along when `forward` has none to read: the top of the head points
    // ahead of a face looking down and behind one looking up.
    Vec3d FacingFromTopOfHead(const Vec3d& forward, const Vec3d& top)
    {
        return forward.Y > 0.0f ? -top : top;
    }
}

TurnedAim TurnAim(const AimAngles& aim, const Quatf& rotation, const PitchLimits& limits)
{
    if (KeepsWorldUp(rotation))
    {
        const float yaw = YawAboutWorldUp(rotation);
        return { { aim.Yaw + yaw, std::clamp(aim.Pitch, limits.Min, limits.Max) }, yaw };
    }
    const Quatf pointed = rotation * Quatf::FromPitchYawRoll(aim.Pitch, aim.Yaw, 0.0f);
    const Vec3d forward = pointed.RotateVector(Vec3d::Forward());
    const float level = std::hypot(forward.X, forward.Z);
    const float pitch = std::atan2(forward.Y, level);
    const bool withinLimits = pitch >= limits.Min - kAtLimitSlack && pitch <= limits.Max + kAtLimitSlack;
    const bool keepsDirection = withinLimits && level > kLevelLengthOfNoYaw;
    const Vec3d heading = keepsDirection ? forward : FacingFromTopOfHead(forward, pointed.RotateVector(Vec3d::Up()));
    const float change = YawChangeTo(heading, aim.Yaw);
    return { { aim.Yaw + change, std::clamp(pitch, limits.Min, limits.Max) }, change };
}

Quatf AimRotationThrough(const Quatf& rotation, const Vec3d& entryNormal, const Vec3d& up)
{
    const float entryAlongUp = entryNormal.Dot(up);
    const float tiltShare = 1.0f - entryAlongUp * entryAlongUp;
    const bool entryFacesAlongUp = tiltShare <= kUprightCosineTolerance;
    if (entryFacesAlongUp || KeepsUp(rotation, up))
        return rotation;

    const Vec3d carriedUp = rotation.RotateVector(up);
    const float carriedAlongUp = carriedUp.Dot(up);
    const Vec3d shortestAxis = carriedUp.Cross(up);
    const float tilt = std::atan2(shortestAxis.Magnitude(), carriedAlongUp);
    Vec3d axis = shortestAxis;
    if (1.0f + carriedAlongUp <= kUprightCosineTolerance)
    {
        // Upside down there is no shortest way back, so the tilt comes out about the line out of the exit.
        axis = ProjectOntoPlane(rotation.RotateVector(entryNormal), up);
        const bool exitFacesAlongUp = axis.Dot(axis) <= kUprightCosineTolerance;
        if (exitFacesAlongUp)
            return rotation;
    }
    return (Quatf::FromAxisAngle(axis, tilt * tiltShare) * rotation).Normalized();
}

AimAngles AimBeforeTurn(const AimAngles& turned, const Quatf& rotation)
{
    const TurnedAim undone = TurnAim(turned, rotation.Conjugate());
    // Turning `undone` forward again lands on `turned` up to whole turns of yaw; its own change of yaw restores them.
    const TurnedAim redone = TurnAim(undone.Aim, rotation);
    return { turned.Yaw - redone.YawChange, undone.Aim.Pitch };
}
