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

TimedCrossing RecordedCrossing(const FrameRelocation& record, double tickSeconds)
{
    const Vec3d& position = record.Before.Position;
    return { .Crossing = { .BodyRotationBefore = record.Before.Rotation,
                           .MappingRotation = record.Mapping.Rotation,
                           .BodyTurn = record.PoseMapping.Rotation,
                           .BodyShift = record.PoseMapping.TransformPoint(position)
                               - record.Mapping.TransformPoint(position) },
             .Time = (static_cast<double>(record.Tick) + record.TickFraction) * tickSeconds,
             .Serial = record.Serial };
}

std::optional<Quatf> LinkRotationToldOf(const World& world, EntityId rig, std::uint32_t serial)
{
    const RelocationTurns* turns = world.TryGetIfRegistered<RelocationTurns>(rig);
    return turns != nullptr ? TurnAt(*turns, serial) : std::nullopt;
}

// Where a tilted crossing told of as `serial` left the rig turned: from there the upright links told of
// next turn it to where the frame's next recorded crossing found it, or to where it is drawn.
Quatf RigRotationAfterTilted(const World& world, EntityId rig, std::uint32_t serial, std::uint32_t drawnSerial,
                             const Quatf& drawnRotation)
{
    const FrameRelocations* relocations = world.TryGetResource<FrameRelocations>();
    Quatf turnedSince = Quatf::Identity();
    for (std::uint32_t later = serial + 1; !SerialBefore(drawnSerial, later); ++later)
    {
        if (const FrameRelocation* record = RecordOf(relocations, rig, later))
            return turnedSince.Conjugate() * record->Before.Rotation;
        const std::optional<Quatf> linkRotation = LinkRotationToldOf(world, rig, later);
        if (!linkRotation)
            break;
        if (KeepsWorldUp(*linkRotation))
            turnedSince = *linkRotation * turnedSince;
    }
    return turnedSince.Conjugate() * drawnRotation;
}

// A crossing told of comes with no time, so it starts at `now`, the first frame the rig is drawn past it. None
// for a serial that was no crossing.
std::optional<TimedCrossing> ToldCrossing(const World& world, EntityId rig, std::uint32_t serial,
                                          const Quatf& rigRotationBefore, const Quatf& rigRotationAfterTilted,
                                          double now)
{
    const std::optional<Quatf> linkRotation = LinkRotationToldOf(world, rig, serial);
    if (!linkRotation)
        return std::nullopt;
    const Quatf rigTurn = KeepsWorldUp(*linkRotation)
        ? *linkRotation
        : rigRotationAfterTilted * rigRotationBefore.Conjugate();
    return TimedCrossing{ .Crossing = { .BodyRotationBefore = rigRotationBefore,
                                        .MappingRotation = *linkRotation,
                                        .BodyTurn = rigTurn },
                          .Time = now,
                          .Serial = serial };
}
} // namespace

void ViewRighting::Clear()
{
    Follower.Drop();
    Presented = {};
    Camera = {};
    Rig = {};
    Step.Reset();
}

void ViewRighting::UpdateHanging(const World& world, EntityId camera, float duration, const CameraEffectClock& now)
{
    if (!Followable(world, camera, duration))
    {
        Clear();
        return;
    }
    const PresentationSample drawn = PresentationSampleOf(world, camera, now.Alpha);
    Follow(world,
           { .Camera = camera, .Rig = PresentationRootOf(world, camera), .Pose = drawn.Pose, .Serial = drawn.Serial },
           duration, now);
}

void ViewRighting::Update(const World& world, const PlacedView& view, float duration, const CameraEffectClock& now)
{
    if (Followable(world, view.Camera, duration))
        Follow(world, view, duration, now);
    else
        Clear();
}

void ViewRighting::Follow(const World& world, const PlacedView& view, float duration, const CameraEffectClock& now)
{
    const Transform3f rig = PresentationPoseOf(world, view.Rig, now.Alpha);
    const PlaceOnRig place{ .ViewInRig = MeasuredFrom(rig, view.Pose), .RigRotation = rig.Rotation };

    const bool sameView = Step.Continues(view.Camera) && view.Rig == Rig;
    const double secondsUndrawn = Step.Advance(view.Camera, now);
    // A view not drawn for longer than it takes to right has nothing to go on from.
    if (!sameView || secondsUndrawn > duration)
        StartOver(world, view, place);
    QueueCrossings(world, view, place, duration, now);

    // The camera's own system can place it elsewhere on its rig past a crossing, as a pitch limit does.
    const Quatf placedTurn = place.ViewInRig.Rotation.Conjugate() * LastPlace.ViewInRig.Rotation;
    Presented = Follower.Ease(now.Seconds(), duration, view.Serial, placedTurn);
    RememberPlaceOncePastCrossings(place, view.Serial);

    // The lean takes back the rig's whole shift from the start, and the rig is still being drawn making it.
    const WorldTransformHistory* history = world.TryGetIfRegistered<WorldTransformHistory>(Rig);
    if (history != nullptr && !Presented.Lean.IsSettled())
        Presented.Lean.Offset += ShiftNotYetDrawn(*history, now.Alpha);
}

PoseLean ViewRighting::LeanFor(EntityId camera) const
{
    return camera.IsValid() && camera == Camera ? Presented.Lean : PoseLean{};
}

ViewRighting::LeanBeingEased ViewRighting::EasingFor(EntityId camera) const
{
    if (!camera.IsValid() || camera != Camera || Presented.Left == 0.0f)
        return {};
    return { .AtCrossing = Presented.AtCrossing, .Left = Presented.Left };
}

bool ViewRighting::Followable(const World& world, EntityId camera, float duration) const
{
    return duration > 0.0f && camera.IsValid() && world.IsAlive(camera)
        && (Follower.IsLeaning() || !ActiveLinksOf(world).empty());
}

void ViewRighting::StartOver(const World& world, const PlacedView& view, const PlaceOnRig& place)
{
    Camera = view.Camera;
    Rig = view.Rig;
    LastPlace = place;
    DropAndFollowFrom(RelocationSerialOf(world, Rig));
}

void ViewRighting::DropAndFollowFrom(std::uint32_t serial)
{
    Follower.Drop();
    FollowedSerial = serial;
}

void ViewRighting::QueueCrossings(const World& world, const PlacedView& view, const PlaceOnRig& place, float duration,
                                  const CameraEffectClock& now)
{
    const std::uint32_t serial = RelocationSerialOf(world, Rig);
    if (SerialBefore(serial, FollowedSerial))
    {
        DropAndFollowFrom(serial);
        return;
    }
    const FrameRelocations* relocations = world.TryGetResource<FrameRelocations>();
    // Each crossing takes the rig up from where the one before left it.
    Quatf rigRotation = LastPlace.RigRotation;
    while (FollowedSerial != serial)
    {
        const std::uint32_t next = FollowedSerial + 1;
        const FrameRelocation* record = RecordOf(relocations, Rig, next);
        const bool drawnPast = !SerialBefore(view.Serial, next);
        if (record == nullptr && !drawnPast)
            return;
        const std::optional<TimedCrossing> crossed = record != nullptr
            ? RecordedCrossing(*record, now.TickSeconds)
            : ToldCrossing(world, Rig, next, rigRotation,
                           RigRotationAfterTilted(world, Rig, next, view.Serial, place.RigRotation), now.Seconds());
        if (!crossed)
        {
            DropAndFollowFrom(serial);
            return;
        }
        rigRotation = crossed->Crossing.BodyTurn * crossed->Crossing.BodyRotationBefore;
        FollowedSerial = next;
        Follower.QueueCrossing(*crossed, LastPlace.ViewInRig, duration, view.TurnDrawnLastFrame);
    }
}

void ViewRighting::RememberPlaceOncePastCrossings(const PlaceOnRig& place, std::uint32_t drawnSerial)
{
    if (drawnSerial == FollowedSerial)
        LastPlace = place;
}

void CameraRightingState::Update(const World& world, EntityId camera, const CameraEffectClock& now)
{
    ActiveHangingCamera.UpdateHanging(world, camera, Settings.Seconds, now);
}
