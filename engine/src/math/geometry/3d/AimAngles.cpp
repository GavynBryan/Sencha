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

    // `Up` is where the link takes the part of the walker's up that lies in the entry's plane.
    struct ExitWalkedOutOf
    {
        Vec3d Front;
        Vec3d Up;
    };

    constexpr float kUnrolledSine = 1.0e-4f;

    bool IsRolled(const ExitWalkedOutOf& exit, const Vec3d& up)
    {
        return std::abs(exit.Front.Cross(exit.Up).Dot(up)) > kUnrolledSine || exit.Up.Dot(up) < -kUnrolledSine;
    }

    // How far off flat the exits with no level way out lean (docs/gameplay/relocation.md, "Where the rule has a seam").
    constexpr float kSeamLeanSine = 0.22f;

    Vec3d LevelWayOut(const ExitWalkedOutOf& exit, const Vec3d& up)
    {
        const Vec3d lean = ProjectOntoPlane(exit.Front, up);
        const Vec3d awayFromItsUp = exit.Front * exit.Up.Dot(up) - exit.Up * exit.Front.Dot(up);
        return UnitOr(lean + awayFromItsUp * kSeamLeanSine, lean);
    }

    struct AxisTurn
    {
        Vec3d Axis;
        float Angle = 0.0f;
    };

    // `from` and `to` are neither equal nor opposite.
    AxisTurn ShortestTurn(const Vec3d& from, const Vec3d& to)
    {
        const Vec3d axis = from.Cross(to);
        return { axis, std::atan2(axis.Magnitude(), from.Dot(to)) };
    }

    // An exact half turn is always the positive one about `along`.
    AxisTurn ShorterTurn(const Quatf& from, const Quatf& to, const Vec3d& along)
    {
        const Quatf turn = to * from.Conjugate();
        const Vec3d axis{ turn.X, turn.Y, turn.Z };
        const float side = axis.Dot(along) < 0.0f ? -1.0f : 1.0f;
        return { axis * side, ShorterWayRound(2.0f * std::atan2(axis.Magnitude(), turn.W * side)) };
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
    const bool entryFacesAlongUp = 1.0f - std::abs(entryAlongUp) <= kUprightCosineTolerance;
    if (entryFacesAlongUp || KeepsUp(rotation, up))
        return rotation;

    const ExitWalkedOutOf exit{ rotation.RotateVector(-entryNormal),
                                rotation.RotateVector(ProjectOntoPlane(up, entryNormal).Normalized()) };
    AxisTurn righting = ShortestTurn(rotation.RotateVector(up), up);
    if (IsRolled(exit, up))
    {
        const Vec3d levelWayIn = ProjectOntoPlane(-entryNormal, up);
        const Vec3d levelWayOut = LevelWayOut(exit, up);
        const float heading = std::atan2(levelWayIn.Cross(levelWayOut).Dot(up), levelWayIn.Dot(levelWayOut));
        righting = ShorterTurn(rotation, Quatf::FromAxisAngle(up, heading), exit.Front);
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
