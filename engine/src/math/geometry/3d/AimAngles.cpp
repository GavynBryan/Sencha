#include <math/geometry/3d/AimAngles.h>

#include <math/geometry/3d/Plane.h>
#include <math/geometry/3d/RigidMapping.h>
#include <math/geometry/3d/UnitOr.h>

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

    // How an exit hangs for a walker: the way it faces, and, in its plane, where the link takes the walker's
    // up as the entry's plane holds it.
    struct ExitHang
    {
        Vec3d Facing;
        Vec3d CarriedUp;
    };

    constexpr float kNegligibleRollSine = 1.0e-4f;

    bool IsRolled(const ExitHang& exit, const Vec3d& up)
    {
        const bool onItsSide = std::abs(exit.Facing.Cross(exit.CarriedUp).Dot(up)) > kNegligibleRollSine;
        const bool upsideDown = exit.CarriedUp.Dot(up) < -kNegligibleRollSine;
        return onItsSide || upsideDown;
    }

    // 12.7 degrees off flat (docs/gameplay/relocation.md, "Where the rule has a seam").
    constexpr float kSeamLeanSine = 0.22f;

    Vec3d LevelWayOut(const ExitHang& exit, const Vec3d& up)
    {
        const Vec3d downhill = ProjectOntoPlane(exit.Facing, up);
        const Vec3d awayFromItsUp = exit.Facing * exit.CarriedUp.Dot(up) - exit.CarriedUp * exit.Facing.Dot(up);
        return UnitOr(downhill + awayFromItsUp * kSeamLeanSine, downhill);
    }

    struct AxisTurn
    {
        Vec3d Axis;
        float Angle = 0.0f;
    };

    // `from` and `to` are neither equal nor opposite.
    AxisTurn TurnBetweenDirections(const Vec3d& from, const Vec3d& to)
    {
        const Vec3d axis = from.Cross(to);
        return { axis, std::atan2(axis.Magnitude(), from.Dot(to)) };
    }

    // An exact half turn is always the positive one about `along`.
    AxisTurn TurnBetweenRotations(const Quatf& from, const Quatf& to, const Vec3d& along)
    {
        const Quatf turn = to * from.Conjugate();
        const Vec3d axis{ turn.X, turn.Y, turn.Z };
        const float side = axis.Dot(along) < 0.0f ? -1.0f : 1.0f;
        return { axis * side, ShorterWayRound(2.0f * std::atan2(axis.Magnitude(), turn.W * side)) };
    }
}

AimAngles AimAlong(const Vec3d& direction)
{
    return { YawOfDirection(direction), std::atan2(direction.Y, std::hypot(direction.X, direction.Z)) };
}

AimAngles StepAim(const AimAngles& from, const AimAngles& to, float most)
{
    return { from.Yaw + std::clamp(ShorterWayRound(to.Yaw - from.Yaw), -most, most),
             from.Pitch + std::clamp(to.Pitch - from.Pitch, -most, most) };
}

TurnedAim TurnAim(const AimAngles& aim, const Quatf& rotation, const PitchLimits& limits)
{
    if (KeepsOwnUp(rotation))
    {
        const float yaw = YawOfRotation(rotation);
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
    const bool entryFacesAlongUp = 1.0f - std::abs(entryAlongUp) <= kUprightCosineTolerance;
    if (entryFacesAlongUp || KeepsUp(rotation, up))
        return rotation;

    const ExitHang exit{ .Facing = rotation.RotateVector(-entryNormal),
                         .CarriedUp = rotation.RotateVector(ProjectOntoPlane(up, entryNormal).Normalized()) };
    AxisTurn righting = TurnBetweenDirections(rotation.RotateVector(up), up);
    if (IsRolled(exit, up))
    {
        const Vec3d levelWayIn = ProjectOntoPlane(-entryNormal, up);
        const Vec3d levelWayOut = LevelWayOut(exit, up);
        const float heading = std::atan2(levelWayIn.Cross(levelWayOut).Dot(up), levelWayIn.Dot(levelWayOut));
        righting = TurnBetweenRotations(rotation, Quatf::FromAxisAngle(up, heading), exit.Facing);
    }
    const float tiltShare = 1.0f - entryAlongUp * entryAlongUp;
    return (Quatf::FromAxisAngle(righting.Axis, righting.Angle * tiltShare) * rotation).Normalized();
}

AimAngles AimBeforeTurn(const AimAngles& turned, const Quatf& rotation)
{
    const TurnedAim undone = TurnAim(turned, rotation.Conjugate());
    // Turning `undone` forward again lands on `turned` up to whole turns of yaw; its own change of yaw restores them.
    const TurnedAim redone = TurnAim(undone.Aim, rotation);
    return { turned.Yaw - redone.YawChange, undone.Aim.Pitch };
}
