#include <world/transform/PoseLean.h>

#include <math/Smoothing.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/relocation/RelocationTurns.h>

#include <algorithm>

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

float ShareEasedOff(double elapsed, double seconds)
{
    return elapsed >= seconds ? 1.0f : static_cast<float>(SmoothStep(elapsed / seconds));
}

PoseLean EaseLean(const PoseLean& lean, double elapsed, double seconds)
{
    if (elapsed >= seconds)
        return {};
    const float settled = ShareEasedOff(elapsed, seconds);
    return { .Offset = lean.Offset * (1.0f - settled), .Turn = Quatf::Slerp(lean.Turn, Quatf::Identity(), settled) };
}

Transform3f LeanedPose(const Transform3f& pose, const PoseLean& lean)
{
    Transform3f leaned = pose;
    leaned.Position = pose.Position + lean.Offset;
    leaned.Rotation = (pose.Rotation * lean.Turn).Normalized();
    return leaned;
}

void LeanFollower::Settle()
{
    Drawn = {};
    DrawnShareLeft = 0.0f;
    Waiting.clear();
}

bool LeanFollower::IsLeaning() const
{
    return !Waiting.empty() || !Drawn.AtCrossing.IsSettled();
}

void LeanFollower::QueueCrossing(const TimedCrossing& crossed, const Transform3f& poseOnBody, double duration,
                                 const std::optional<Quatf>& turnDrawn)
{
    const bool latestIsDrawn = Waiting.empty();
    const Easing latest = latestIsDrawn ? Drawn : Waiting.back();
    if (KeepsWorldUp(crossed.Crossing.MappingRotation))
    {
        if (latest.AtCrossing.IsSettled())
            return;
        Easing carried = latest;
        carried.AtCrossing.Offset = crossed.Crossing.MappingRotation.RotateVector(latest.AtCrossing.Offset);
        carried.Serial = crossed.Serial;
        Waiting.push_back(carried);
        return;
    }
    PoseLean before = EaseLean(latest.AtCrossing, crossed.Seconds - latest.StartSeconds, duration);
    if (turnDrawn && latestIsDrawn)
        before.Turn = *turnDrawn;
    Waiting.push_back({ .AtCrossing = LeanAfterCrossing(crossed.Crossing, poseOnBody, before),
                        .StartSeconds = crossed.Seconds,
                        .Serial = crossed.Serial });
}

void LeanFollower::DrawCrossingsUpTo(std::uint32_t drawnSerial, const Quatf& placedTurn)
{
    const auto firstWaiting = std::find_if(Waiting.begin(), Waiting.end(), [&](const Easing& easing) {
        return SerialBefore(drawnSerial, easing.Serial);
    });
    if (firstWaiting == Waiting.begin())
        return;
    Drawn = *(firstWaiting - 1);
    Waiting.erase(Waiting.begin(), firstWaiting);
    Quatf& turn = Drawn.AtCrossing.Turn;
    turn = (placedTurn * turn).Normalized();
}

PoseLean LeanFollower::EaseTo(double seconds, double duration)
{
    const double elapsed = seconds - Drawn.StartSeconds;
    const PoseLean lean = EaseLean(Drawn.AtCrossing, elapsed, duration);
    if (lean.IsSettled())
    {
        Drawn.AtCrossing = {};
        DrawnShareLeft = 0.0f;
        return {};
    }
    DrawnShareLeft = 1.0f - ShareEasedOff(elapsed, duration);
    return lean;
}
