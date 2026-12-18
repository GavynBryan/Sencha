#include <camera/CameraRightingState.h>

#include <ecs/World.h>
#include <math/Angle.h>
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
             .Rotation = record.Mapping.Rotation,
             .RigTurn = record.PoseMapping.Rotation,
             .RigShift = record.PoseMapping.TransformPoint(centre) - record.Mapping.TransformPoint(centre) };
}

// The turn of a tilted crossing this machine did not make, which its owner is sent.
std::optional<Quatf> TiltToldOf(const World& world, EntityId entity, std::uint32_t serial)
{
    const RelocationTurns* turns = world.TryGetIfRegistered<RelocationTurns>(entity);
    const std::optional<Quatf> turn = turns != nullptr ? TurnBetween(*turns, serial - 1, serial) : std::nullopt;
    return turn && !KeepsWorldUp(*turn) ? turn : std::nullopt;
}

CameraViewOffset ViewOffsetOf(const ViewLean& lean, const Quatf& upright)
{
    const Vec3d turn = lean.Turn.ToPitchYawRoll();
    return { .Rotation = Vec3d(ToDegrees(turn.X), ToDegrees(turn.Y), ToDegrees(turn.Z)),
             .Translation = upright.Conjugate().RotateVector(lean.Offset) };
}
} // namespace

ViewLean LeanAfterCrossing(const RigCrossing& crossing, const Transform3f& viewInRig, const ViewLean& before)
{
    const Quatf rigAfter = crossing.RigTurn * crossing.RigRotationBefore;
    const Vec3d eyeBefore = crossing.RigRotationBefore.RotateVector(viewInRig.Position) + before.Offset;
    const Quatf carried = crossing.Rotation * crossing.RigRotationBefore * viewInRig.Rotation * before.Turn;
    return { .Offset = crossing.Rotation.RotateVector(eyeBefore) - rigAfter.RotateVector(viewInRig.Position)
                 - crossing.RigShift,
             .Turn = ((rigAfter * viewInRig.Rotation).Conjugate() * carried).Normalized() };
}

ViewLean EaseLean(const ViewLean& lean, double elapsed, double seconds)
{
    if (elapsed >= seconds)
        return {};
    const float settled = static_cast<float>(SmoothStep(elapsed / seconds));
    return { .Offset = lean.Offset * (1.0f - settled), .Turn = Quatf::Slerp(lean.Turn, Quatf::Identity(), settled) };
}

void CameraRightingState::Drop()
{
    Shown.reset();
    Undrawn.clear();
}

void CameraRightingState::Clear()
{
    Drop();
    Presented = {};
    Camera = {};
    Rig = {};
    Step.Reset();
}

void CameraRightingState::Update(const World& world, EntityId camera, const CameraEffectClock& now)
{
    const bool nothingToFollow = !Shown && Undrawn.empty() && ActiveLinksOf(world).empty();
    if (nothingToFollow || !(Settings.Seconds > 0.0f) || !camera.IsValid() || !world.IsAlive(camera))
    {
        Clear();
        return;
    }
    const PresentationSample drawn = PresentationSampleOf(world, camera, now.Alpha);
    const bool continues = Step.Continues(camera) && PresentationRootOf(world, camera) == Rig;
    // A view not drawn for longer than it takes to right has nothing to go on from.
    if (Step.Advance(camera, now) > Settings.Seconds || !continues)
        StartFollowing(world, drawn, camera, now.Alpha);
    FollowCrossings(world, now);

    const Transform3f rig = PresentationPoseOf(world, Rig, now.Alpha);
    const Transform3f viewInRig = MeasuredFrom(rig, drawn.Pose);
    ShowWhatIsDrawnPast(drawn.Serial, viewInRig.Rotation);
    if (drawn.Serial == Serial)
    {
        ViewInRig = viewInRig;
        RigRotation = rig.Rotation;
    }

    Presented = {};
    if (Shown && now.Seconds() - Shown->StartSeconds >= Settings.Seconds)
        Shown.reset();
    if (!Shown)
        return;
    ViewLean lean = EaseLean(Shown->AtCrossing, now.Seconds() - Shown->StartSeconds, Settings.Seconds);
    // The lean takes back the rig's whole shift from the start, and the rig is still being drawn making it.
    if (const WorldTransformHistory* history = world.TryGetIfRegistered<WorldTransformHistory>(Rig))
        lean.Offset += ShiftNotYetDrawn(*history, now.Alpha);
    Presented = ViewOffsetOf(lean, drawn.Pose.Rotation);
}

CameraViewOffset CameraRightingState::OffsetFor(EntityId camera) const
{
    return camera.IsValid() && camera == Camera ? Presented : CameraViewOffset{};
}

void CameraRightingState::StartFollowing(const World& world, const PresentationSample& drawn, EntityId camera,
                                         double alpha)
{
    Drop();
    Camera = camera;
    Rig = PresentationRootOf(world, camera);
    Serial = RelocationSerialOf(world, Rig);
    const Transform3f rig = PresentationPoseOf(world, Rig, alpha);
    RigRotation = rig.Rotation;
    ViewInRig = MeasuredFrom(rig, drawn.Pose);
}

void CameraRightingState::FollowCrossings(const World& world, const CameraEffectClock& now)
{
    const std::uint32_t serial = RelocationSerialOf(world, Rig);
    while (Serial != serial)
    {
        const std::optional<TimedCrossing> crossed =
            SerialBefore(serial, Serial) ? std::nullopt : CrossingTo(world, Serial + 1, now);
        // A jump that is no crossing, or one taken back.
        if (!crossed)
        {
            Drop();
            Serial = serial;
            return;
        }
        GoThrough(*crossed, ++Serial);
    }
}

std::optional<CameraRightingState::TimedCrossing> CameraRightingState::CrossingTo(
    const World& world, std::uint32_t serial, const CameraEffectClock& now) const
{
    const FrameRelocations* relocations = world.TryGetResource<FrameRelocations>();
    if (const FrameRelocation* record = RecordOf(relocations, Rig, serial))
    {
        const double ticks = static_cast<double>(now.Tick) - relocations->TicksSince(*record) + record->TickFraction;
        return TimedCrossing{ .Crossing = CrossingOfRecord(*record), .Seconds = ticks * now.TickSeconds };
    }
    const std::optional<Quatf> tilt = TiltToldOf(world, Rig, serial);
    if (!tilt)
        return std::nullopt;
    const Quatf rigNow = PresentationPoseOf(world, Rig, now.Alpha).Rotation;
    return TimedCrossing{ .Crossing = { .RigRotationBefore = RigRotation,
                                        .Rotation = *tilt,
                                        .RigTurn = rigNow * RigRotation.Conjugate() },
                          .Seconds = now.Seconds() };
}

void CameraRightingState::GoThrough(const TimedCrossing& crossed, std::uint32_t serial)
{
    const RigCrossing& crossing = crossed.Crossing;
    const std::optional<Easing> latest = Undrawn.empty() ? Shown : std::optional(Undrawn.back());
    if (KeepsWorldUp(crossing.Rotation))
    {
        if (!latest)
            return;
        Easing carried = *latest;
        carried.AtCrossing.Offset = crossing.Rotation.RotateVector(carried.AtCrossing.Offset);
        carried.Serial = serial;
        Undrawn.push_back(carried);
        return;
    }
    const ViewLean before =
        latest ? EaseLean(latest->AtCrossing, crossed.Seconds - latest->StartSeconds, Settings.Seconds) : ViewLean{};
    Undrawn.push_back(Easing{ .AtCrossing = LeanAfterCrossing(crossing, ViewInRig, before),
                              .StartSeconds = crossed.Seconds,
                              .Serial = serial });
}

// Where the camera is placed on its rig past a crossing is its own business: a pitch limit can
// have changed it. The lean is off that place, so the first view drawn is the carried one.
void CameraRightingState::ShowWhatIsDrawnPast(std::uint32_t drawnSerial, const Quatf& viewInRig)
{
    const auto stillBefore = std::ranges::find_if(Undrawn, [&](const Easing& easing) {
        return SerialBefore(drawnSerial, easing.Serial);
    });
    if (stillBefore == Undrawn.begin())
        return;
    Shown = *(stillBefore - 1);
    Shown->AtCrossing.Turn = (viewInRig.Conjugate() * ViewInRig.Rotation * Shown->AtCrossing.Turn).Normalized();
    Undrawn.erase(Undrawn.begin(), stillBefore);
}
