#include <camera/CameraRightingState.h>

#include <camera/CameraViewOffset.h>
#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>
#include <world/transform/TransformHistory.h>
#include <zone/ResolvedLinks.h>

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

BodyCrossing CrossingOfRecord(const FrameRelocation& record)
{
    const Vec3d& centre = record.Before.Position;
    return { .BodyRotationBefore = record.Before.Rotation,
             .MappingRotation = record.Mapping.Rotation,
             .BodyTurn = record.PoseMapping.Rotation,
             .BodyShift = record.PoseMapping.TransformPoint(centre) - record.Mapping.TransformPoint(centre) };
}

std::optional<Quatf> TurnToldOf(const World& world, EntityId entity, std::uint32_t serial)
{
    const RelocationTurns* turns = world.TryGetIfRegistered<RelocationTurns>(entity);
    return turns != nullptr ? TurnAt(*turns, serial) : std::nullopt;
}
} // namespace

void ViewRighting::SettleAt(std::uint32_t serial)
{
    Lean.Settle();
    FollowedSerial = serial;
}

void ViewRighting::Clear()
{
    Lean.Settle();
    Presented = {};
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
    // The camera's own system can place it elsewhere on its rig past a crossing, as a pitch limit does.
    Lean.DrawCrossingsUpTo(view.Serial, viewInRig.Rotation.Conjugate() * ViewInRigLastFrame.Rotation);
    if (view.Serial == FollowedSerial)
        RememberPlaceOnRig(rig, viewInRig);
    Presented = LeanDrawnAt(world, now);
}

PoseLean ViewRighting::LeanFor(EntityId camera) const
{
    return camera.IsValid() && camera == Camera ? Presented : PoseLean{};
}

ViewRighting::LeanBeingEased ViewRighting::EasingFor(EntityId camera) const
{
    if (!camera.IsValid() || camera != Camera || Lean.ShareLeft() == 0.0f)
        return {};
    return { .AtCrossing = Lean.LeanAtCrossing(), .Left = Lean.ShareLeft() };
}

bool ViewRighting::Followable(const World& world, EntityId camera) const
{
    return Seconds > 0.0f && camera.IsValid() && world.IsAlive(camera)
        && (Lean.IsLeaning() || !ActiveLinksOf(world).empty());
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
    SettleAt(RelocationSerialOf(world, Rig));
    const Transform3f rig = PresentationPoseOf(world, Rig, now.Alpha);
    RememberPlaceOnRig(rig, MeasuredFrom(rig, view.Pose));
}

void ViewRighting::FollowCrossings(const World& world, const PlacedView& view, const CameraEffectClock& now)
{
    const std::uint32_t serial = RelocationSerialOf(world, Rig);
    if (SerialBefore(serial, FollowedSerial))
    {
        SettleAt(serial);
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
            SettleAt(serial);
            return;
        }
        FollowedSerial = crossedSerial;
        Lean.QueueCrossing(*crossed, ViewInRigLastFrame, Seconds, view.TurnDrawnLastFrame);
    }
}

bool ViewRighting::CanReadCrossing(const World& world, std::uint32_t serial, std::uint32_t drawnSerial) const
{
    return RecordOf(world.TryGetResource<FrameRelocations>(), Rig, serial) != nullptr
        || !SerialBefore(drawnSerial, serial);
}

std::optional<TimedCrossing> ViewRighting::CrossingThatReached(
    const World& world, std::uint32_t serial, const CameraEffectClock& now) const
{
    if (const FrameRelocation* record = RecordOf(world.TryGetResource<FrameRelocations>(), Rig, serial))
        return TimedCrossing{ .Crossing = CrossingOfRecord(*record),
                              .Seconds = (static_cast<double>(record->Tick) + record->TickFraction) * now.TickSeconds,
                              .Serial = serial };
    const std::optional<Quatf> turn = TurnToldOf(world, Rig, serial);
    if (!turn)
        return std::nullopt;
    const Quatf rigRotationNow = PresentationPoseOf(world, Rig, now.Alpha).Rotation;
    return TimedCrossing{ .Crossing = { .BodyRotationBefore = RigRotationLastFrame,
                                        .MappingRotation = *turn,
                                        .BodyTurn = rigRotationNow * RigRotationLastFrame.Conjugate() },
                          .Seconds = now.Seconds(),
                          .Serial = serial };
}

void ViewRighting::RememberPlaceOnRig(const Transform3f& rig, const Transform3f& viewInRig)
{
    ViewInRigLastFrame = viewInRig;
    RigRotationLastFrame = rig.Rotation;
}

PoseLean ViewRighting::LeanDrawnAt(const World& world, const CameraEffectClock& now)
{
    PoseLean lean = Lean.EaseTo(now.Seconds(), Seconds);
    if (lean.IsSettled())
        return lean;
    // The lean takes back the rig's whole shift from the start, and the rig is still being drawn making it.
    if (const WorldTransformHistory* history = world.TryGetIfRegistered<WorldTransformHistory>(Rig))
        lean.Offset += ShiftNotYetDrawn(*history, now.Alpha);
    return lean;
}

void CameraRightingState::Update(const World& world, EntityId camera, const CameraEffectClock& now)
{
    ActiveHangingCamera.UpdateHanging(world, camera, Settings.Seconds, now);
}
