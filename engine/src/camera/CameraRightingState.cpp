#include <camera/CameraRightingState.h>

#include <camera/CameraViewOffset.h>
#include <ecs/World.h>
#include <math/Smoothing.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>
#include <world/transform/TransformHistory.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>

namespace
{
const FrameRelocation* RecordOf(const FrameRelocations* relocations, EntityId entity, std::uint32_t serial)
{
    if (relocations == nullptr)
        return nullptr;
    for (const FrameRelocation& relocation : relocations->All())
        if (relocation.Entity == entity && relocation.Serial == serial)
            return &relocation;
    return nullptr;
}

RigCrossing CrossingOfRecord(const FrameRelocation& record)
{
    const Vec3d& centre = record.Before.Position;
    return { .RigRotationBefore = record.Before.Rotation,
             .LinkRotation = record.Mapping.Rotation,
             .RigTurn = record.PoseMapping.Rotation,
             .RigShift = record.PoseMapping.TransformPoint(centre) - record.Mapping.TransformPoint(centre) };
}

std::optional<Quatf> TurnToldOf(const World& world, EntityId entity, std::uint32_t serial)
{
    const RelocationTurns* turns = world.TryGetIfRegistered<RelocationTurns>(entity);
    return turns != nullptr ? TurnAt(*turns, serial) : std::nullopt;
}
} // namespace

ViewLean LeanAfterCrossing(const RigCrossing& crossing, const Transform3f& viewInRig, const ViewLean& before)
{
    const Quatf rigRotationAfter = crossing.RigTurn * crossing.RigRotationBefore;

    const Vec3d viewFromRigBefore = crossing.RigRotationBefore.RotateVector(viewInRig.Position) + before.Offset;
    const Quatf viewRotationBefore = crossing.RigRotationBefore * viewInRig.Rotation * before.Turn;
    const Vec3d viewFromRigCarried = crossing.LinkRotation.RotateVector(viewFromRigBefore);
    const Quatf viewRotationCarried = crossing.LinkRotation * viewRotationBefore;

    const Vec3d viewFromRigPlaced = rigRotationAfter.RotateVector(viewInRig.Position);
    const Quatf viewRotationPlaced = rigRotationAfter * viewInRig.Rotation;

    return { .Offset = viewFromRigCarried - viewFromRigPlaced - crossing.RigShift,
             .Turn = (viewRotationPlaced.Conjugate() * viewRotationCarried).Normalized() };
}

float ShareEasedOff(double elapsed, double seconds)
{
    return elapsed >= seconds ? 1.0f : static_cast<float>(SmoothStep(elapsed / seconds));
}

ViewLean EaseLean(const ViewLean& lean, double elapsed, double seconds)
{
    if (elapsed >= seconds)
        return {};
    const float settled = ShareEasedOff(elapsed, seconds);
    return { .Offset = lean.Offset * (1.0f - settled), .Turn = Quatf::Slerp(lean.Turn, Quatf::Identity(), settled) };
}

Transform3f LeanedPose(const Transform3f& pose, const ViewLean& lean)
{
    Transform3f leaned = pose;
    leaned.Position = pose.Position + lean.Offset;
    leaned.Rotation = (pose.Rotation * lean.Turn).Normalized();
    return leaned;
}

void ViewRighting::ForgetEasings(std::uint32_t followedSerial)
{
    Easings.assign(1, Easing{});
    FollowedSerial = followedSerial;
}

void ViewRighting::Clear()
{
    Easings.clear();
    Presented = {};
    PresentedShareLeft = 0.0f;
    Camera = {};
    Rig = {};
    Step.Reset();
}

bool ViewRighting::BeginUpdate(const World& world, EntityId camera, float seconds)
{
    Seconds = seconds;
    if (Followable(world, camera))
        return true;
    Clear();
    return false;
}

void ViewRighting::UpdateHanging(const World& world, EntityId camera, float seconds, const CameraEffectClock& now)
{
    if (!BeginUpdate(world, camera, seconds))
        return;
    const PresentationSample drawn = PresentationSampleOf(world, camera, now.Alpha);
    Follow(world,
           { .Camera = camera, .Rig = PresentationRootOf(world, camera), .Pose = drawn.Pose, .Serial = drawn.Serial },
           now);
}

void ViewRighting::Update(const World& world, const PlacedView& view, float seconds, const CameraEffectClock& now)
{
    if (BeginUpdate(world, view.Camera, seconds))
        Follow(world, view, now);
}

void ViewRighting::Follow(const World& world, const PlacedView& view, const CameraEffectClock& now)
{
    RestartUnlessContinued(world, view, now);
    FollowCrossings(world, view, now);

    const Transform3f rig = PresentationPoseOf(world, Rig, now.Alpha);
    const Transform3f viewInRig = MeasuredFrom(rig, view.Pose);
    ShowLatestDrawnEasing(view.Serial, viewInRig.Rotation);
    if (view.Serial == FollowedSerial)
        RememberPlaceOnRig(rig, viewInRig);
    Presented = LeanDrawnAt(world, now);
}

ViewLean ViewRighting::LeanFor(EntityId camera) const
{
    return camera.IsValid() && camera == Camera ? Presented : ViewLean{};
}

ViewRighting::LeanBeingEased ViewRighting::EasingFor(EntityId camera) const
{
    if (!camera.IsValid() || camera != Camera || PresentedShareLeft == 0.0f)
        return {};
    return { .AtCrossing = Easings.front().AtCrossing, .Left = PresentedShareLeft };
}

bool ViewRighting::Followable(const World& world, EntityId camera) const
{
    const bool leaning = Easings.size() > 1 || (!Easings.empty() && !Easings.front().AtCrossing.IsSettled());
    return Seconds > 0.0f && camera.IsValid() && world.IsAlive(camera)
        && (leaning || !ActiveLinksOf(world).empty());
}

void ViewRighting::RestartUnlessContinued(const World& world, const PlacedView& view, const CameraEffectClock& now)
{
    const bool sameView = Step.Continues(view.Camera) && view.Rig == Rig;
    const double secondsUndrawn = Step.Advance(view.Camera, now);
    // A view not drawn for longer than it takes to right has nothing to go on from.
    if (sameView && secondsUndrawn <= Seconds)
        return;
    Camera = view.Camera;
    Rig = view.Rig;
    ForgetEasings(RelocationSerialOf(world, Rig));
    const Transform3f rig = PresentationPoseOf(world, Rig, now.Alpha);
    RememberPlaceOnRig(rig, MeasuredFrom(rig, view.Pose));
}

void ViewRighting::FollowCrossings(const World& world, const PlacedView& view, const CameraEffectClock& now)
{
    const std::uint32_t serial = RelocationSerialOf(world, Rig);
    if (SerialBefore(serial, FollowedSerial))
    {
        ForgetEasings(serial);
        return;
    }
    while (FollowedSerial != serial)
    {
        const std::uint32_t crossedSerial = FollowedSerial + 1;
        if (!CanReadCrossing(world, crossedSerial, view.Serial))
            return;
        const std::optional<TimedCrossing> crossed = CrossingThatReached(world, crossedSerial, now);
        if (!crossed)
        {
            ForgetEasings(serial);
            return;
        }
        FollowedSerial = crossedSerial;
        QueueCrossing(*crossed, crossedSerial, view.TurnDrawnLastFrame);
    }
}

bool ViewRighting::CanReadCrossing(const World& world, std::uint32_t serial, std::uint32_t drawnSerial) const
{
    return RecordOf(world.TryGetResource<FrameRelocations>(), Rig, serial) != nullptr
        || !SerialBefore(drawnSerial, serial);
}

std::optional<ViewRighting::TimedCrossing> ViewRighting::CrossingThatReached(
    const World& world, std::uint32_t serial, const CameraEffectClock& now) const
{
    if (const FrameRelocation* record = RecordOf(world.TryGetResource<FrameRelocations>(), Rig, serial))
        return TimedCrossing{ .Crossing = CrossingOfRecord(*record),
                              .Seconds = (static_cast<double>(record->Tick) + record->TickFraction) * now.TickSeconds };
    const std::optional<Quatf> turn = TurnToldOf(world, Rig, serial);
    if (!turn)
        return std::nullopt;
    const Quatf rigRotationNow = PresentationPoseOf(world, Rig, now.Alpha).Rotation;
    return TimedCrossing{ .Crossing = { .RigRotationBefore = RigRotationLastFrame,
                                        .LinkRotation = *turn,
                                        .RigTurn = rigRotationNow * RigRotationLastFrame.Conjugate() },
                          .Seconds = now.Seconds() };
}

void ViewRighting::QueueCrossing(const TimedCrossing& crossed, std::uint32_t serial,
                                 const std::optional<Quatf>& turnDrawn)
{
    const Easing latest = Easings.back();
    if (KeepsWorldUp(crossed.Crossing.LinkRotation))
    {
        if (latest.AtCrossing.IsSettled())
            return;
        Easing carried = latest;
        carried.AtCrossing.Offset = crossed.Crossing.LinkRotation.RotateVector(latest.AtCrossing.Offset);
        carried.Serial = serial;
        Easings.push_back(carried);
        return;
    }
    ViewLean before = EaseLean(latest.AtCrossing, crossed.Seconds - latest.StartSeconds, Seconds);
    const bool latestIsDrawn = Easings.size() == 1;
    if (turnDrawn && latestIsDrawn)
        before.Turn = *turnDrawn;
    Easings.push_back({ .AtCrossing = LeanAfterCrossing(crossed.Crossing, ViewInRigLastFrame, before),
                        .StartSeconds = crossed.Seconds,
                        .Serial = serial });
}

// Where the camera is placed on its rig past a crossing is its own business: a pitch limit can
// have changed it. The lean is off that place, so the first view drawn is the carried one.
void ViewRighting::ShowLatestDrawnEasing(std::uint32_t drawnSerial, const Quatf& viewRotationInRig)
{
    const auto firstWaiting = std::find_if(Easings.begin() + 1, Easings.end(), [&](const Easing& easing) {
        return SerialBefore(drawnSerial, easing.Serial);
    });
    if (firstWaiting == Easings.begin() + 1)
        return;
    Easings.erase(Easings.begin(), firstWaiting - 1);
    Quatf& turn = Easings.front().AtCrossing.Turn;
    turn = (viewRotationInRig.Conjugate() * ViewInRigLastFrame.Rotation * turn).Normalized();
}

void ViewRighting::RememberPlaceOnRig(const Transform3f& rig, const Transform3f& viewInRig)
{
    ViewInRigLastFrame = viewInRig;
    RigRotationLastFrame = rig.Rotation;
}

ViewLean ViewRighting::LeanDrawnAt(const World& world, const CameraEffectClock& now)
{
    Easing& drawn = Easings.front();
    const double elapsed = now.Seconds() - drawn.StartSeconds;
    ViewLean lean = EaseLean(drawn.AtCrossing, elapsed, Seconds);
    if (lean.IsSettled())
    {
        drawn.AtCrossing = {};
        PresentedShareLeft = 0.0f;
        return {};
    }
    PresentedShareLeft = 1.0f - ShareEasedOff(elapsed, Seconds);
    // The lean takes back the rig's whole shift from the start, and the rig is still being drawn making it.
    if (const WorldTransformHistory* history = world.TryGetIfRegistered<WorldTransformHistory>(Rig))
        lean.Offset += ShiftNotYetDrawn(*history, now.Alpha);
    return lean;
}

void CameraRightingState::Update(const World& world, EntityId camera, const CameraEffectClock& now)
{
    ActiveHangingCamera.UpdateHanging(world, camera, Settings.Seconds, now);
}
