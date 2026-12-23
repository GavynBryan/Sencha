#include <world/transform/PoseLean.h>

#include <math/Smoothing.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/relocation/RelocationSerial.h>

#include <algorithm>
#include <cassert>

namespace
{
bool HasEasedOff(double elapsed, double duration)
{
    return duration <= 0.0 || elapsed >= duration;
}
} // namespace

PoseLean LeanAfterCrossing(const BodyCrossing& crossing, const Transform3f& poseOnBody, const PoseLean& before)
{
    const Quatf bodyRotationAfter = crossing.BodyTurn * crossing.BodyRotationBefore;

    const Vec3d fromBodyBefore = crossing.BodyRotationBefore.RotateVector(poseOnBody.Position) + before.Offset;
    const Quatf rotationBefore = crossing.BodyRotationBefore * poseOnBody.Rotation * before.Turn;
    const Vec3d fromBodyCarried = crossing.MappingRotation.RotateVector(fromBodyBefore);
    const Quatf rotationCarried = crossing.MappingRotation * rotationBefore;

    const Vec3d fromBodyPlaced = bodyRotationAfter.RotateVector(poseOnBody.Position);
    const Quatf rotationPlaced = bodyRotationAfter * poseOnBody.Rotation;

    return { .Offset = fromBodyCarried - fromBodyPlaced - crossing.BodyShift,
             .Turn = (rotationPlaced.Conjugate() * rotationCarried).Normalized() };
}

float ShareEasedOff(double elapsed, double duration)
{
    return HasEasedOff(elapsed, duration) ? 1.0f : static_cast<float>(SmoothStep(elapsed / duration));
}

PoseLean EaseLean(const PoseLean& lean, double elapsed, double duration)
{
    if (HasEasedOff(elapsed, duration))
        return {};
    const float easedOff = ShareEasedOff(elapsed, duration);
    return { .Offset = lean.Offset * (1.0f - easedOff), .Turn = Quatf::Slerp(lean.Turn, Quatf::Identity(), easedOff) };
}

Transform3f LeanedPose(const Transform3f& pose, const PoseLean& lean)
{
    Transform3f leaned = pose;
    leaned.Position = pose.Position + lean.Offset;
    leaned.Rotation = (pose.Rotation * lean.Turn).Normalized();
    return leaned;
}

void LeanFollower::Drop()
{
    EasedFrom = {};
    WaitingCount = 0;
}

bool LeanFollower::IsLeaning() const
{
    return WaitingCount > 0 || !EasedFrom.AtCrossing.IsSettled();
}

bool LeanFollower::QueueCrossing(const TimedCrossing& crossed, const Transform3f& poseOnBody, double duration,
                                 std::uint32_t drawnSerial, const std::optional<Quatf>& turnDrawn)
{
    const Easing& latest = WaitingCount == 0 ? EasedFrom : InWaiting().back();
    // Equal for a part drawn past both: a client need not be told of its serial when its body crosses.
    assert((!IsLeaning() || !SerialBefore(crossed.Serial, latest.Serial))
           && "no crossing is queued with an older serial than the one before it");
    if (KeepsUp(crossed.Crossing.MappingRotation, crossed.Crossing.Up))
        return latest.AtCrossing.IsSettled() || Wait(CarriedUpright(latest, crossed), drawnSerial);
    PoseLean before = EaseLean(latest.AtCrossing, crossed.Time - latest.StartTime, duration);
    if (turnDrawn && WaitingCount == 0)
        before.Turn = *turnDrawn;
    return Wait({ .AtCrossing = LeanAfterCrossing(crossed.Crossing, poseOnBody, before),
                  .StartTime = crossed.Time,
                  .Serial = crossed.Serial },
                drawnSerial);
}

bool LeanFollower::Wait(const Easing& easing, std::uint32_t drawnSerial)
{
    // A body drawn past this crossing is past every one before it, and only the last passed is eased from.
    if (!SerialBefore(drawnSerial, easing.Serial))
        WaitingCount = 0;
    // The limit counts the one eased from as well as those waiting, so a leaning pose has one place fewer.
    else if (WaitingCount + (EasedFrom.AtCrossing.IsSettled() ? 0 : 1) == kMostCrossings)
    {
        Drop();
        return false;
    }
    Waiting[WaitingCount++] = easing;
    return true;
}

LeanFollower::Easing LeanFollower::CarriedUpright(const Easing& easing, const TimedCrossing& crossed)
{
    Easing carried = easing;
    carried.AtCrossing.Offset = crossed.Crossing.MappingRotation.RotateVector(easing.AtCrossing.Offset);
    carried.Serial = crossed.Serial;
    return carried;
}

EasedLean LeanFollower::Ease(double now, double duration, std::uint32_t drawnSerial, const Quatf& placedTurn)
{
    EaseFromTheLastCrossingPassed(drawnSerial, placedTurn);
    const double elapsed = now - EasedFrom.StartTime;
    const PoseLean lean = EaseLean(EasedFrom.AtCrossing, elapsed, duration);
    if (lean.IsSettled())
    {
        EasedFrom.AtCrossing = {};
        return {};
    }
    return { .Lean = lean, .AtCrossing = EasedFrom.AtCrossing, .Left = 1.0f - ShareEasedOff(elapsed, duration) };
}

void LeanFollower::EaseFromTheLastCrossingPassed(std::uint32_t drawnSerial, const Quatf& placedTurn)
{
    const auto waitingEnd = Waiting.begin() + static_cast<std::ptrdiff_t>(WaitingCount);
    const auto firstNotPassed = std::find_if(Waiting.begin(), waitingEnd, [&](const Easing& easing) {
        return SerialBefore(drawnSerial, easing.Serial);
    });
    if (firstNotPassed == Waiting.begin())
        return;
    EasedFrom = *(firstNotPassed - 1);
    WaitingCount = static_cast<std::size_t>(std::move(firstNotPassed, waitingEnd, Waiting.begin()) - Waiting.begin());
    Quatf& turn = EasedFrom.AtCrossing.Turn;
    turn = (placedTurn * turn).Normalized();
}
