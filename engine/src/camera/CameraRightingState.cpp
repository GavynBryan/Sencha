#include <camera/CameraRightingState.h>

#include <camera/CameraViewOffset.h>
#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/GravityFrame.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>
#include <zone/ResolvedLinks.h>

#include <utility>

namespace
{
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
    const Vec3d up = GravityOf(world, rig).Up;
    Quatf turnedSince = Quatf::Identity();
    for (std::uint32_t later = serial + 1; !SerialBefore(drawnSerial, later); ++later)
    {
        if (const FrameRelocation* record = relocations != nullptr ? relocations->Find(rig, later) : nullptr)
            return turnedSince.Conjugate() * record->Before.Rotation;
        const std::optional<Quatf> linkRotation = LinkRotationToldOf(world, rig, later);
        if (!linkRotation)
            break;
        if (KeepsUp(*linkRotation, up))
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
    const Vec3d up = GravityOf(world, rig).Up;
    const Quatf rigTurn = KeepsUp(*linkRotation, up)
        ? *linkRotation
        : rigRotationAfterTilted * rigRotationBefore.Conjugate();
    return TimedCrossing{ .Crossing = { .BodyRotationBefore = rigRotationBefore,
                                        .MappingRotation = *linkRotation,
                                        .BodyTurn = rigTurn,
                                        .Up = up },
                          .Time = now,
                          .Serial = serial };
}

// The crossing that made the rig's `serial`, from whatever this machine knows of it. `recorded` is its record, if any.
std::optional<TimedCrossing> CrossingBehind(const World& world, const FrameRelocation* recorded, const PlacedView& view,
                                            std::uint32_t serial, const Quatf& rigRotationBefore,
                                            const Quatf& rigRotationDrawn, const CameraEffectClock& now)
{
    if (recorded != nullptr)
        return TimedCrossingOf(*recorded, now.TickSeconds);
    const FrameRelocations* relocations = world.TryGetResource<FrameRelocations>();
    if (const MirroredCrossing* mirrored =
            relocations != nullptr ? relocations->FindMirrored(view.Rig, serial) : nullptr)
        return TimedCrossingOf(*mirrored, now.TickSeconds);
    return ToldCrossing(world, view.Rig, serial, rigRotationBefore,
                        RigRotationAfterTilted(world, view.Rig, serial, view.Serial, rigRotationDrawn), now.Seconds());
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
    const PresentationSample placed = PlacedSampleOf(world, camera, now.Alpha);
    Follow(world,
           { .Camera = camera, .Rig = PresentationRootOf(world, camera), .Pose = placed.Pose, .Serial = placed.Serial },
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
    const Transform3f rig = PlacedPoseOf(world, view.Rig, now.Alpha);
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

    if (const WorldTransformHistory* history = world.TryGetIfRegistered<WorldTransformHistory>(Rig))
        Presented.Lean = LeanOffPlacedPose(Presented.Lean, *history, now.Alpha);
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
        const FrameRelocation* record = relocations != nullptr ? relocations->Find(Rig, next) : nullptr;
        const bool drawnPast = !SerialBefore(view.Serial, next);
        if (record == nullptr && !drawnPast)
            return;
        const std::optional<TimedCrossing> crossed =
            CrossingBehind(world, record, view, next, rigRotation, place.RigRotation, now);
        if (!crossed)
        {
            DropAndFollowFrom(serial);
            return;
        }
        rigRotation = crossed->Crossing.BodyTurn * crossed->Crossing.BodyRotationBefore;
        FollowedSerial = next;
        if (!Follower.QueueCrossing(*crossed, LastPlace.ViewInRig, duration, view.Serial, view.TurnDrawnLastFrame))
            ++RefusedInAll;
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

void CameraRightingState::ReportRefusals(Logger& log)
{
    const std::uint64_t refused = ActiveHangingCamera.Refused();
    const RepeatedFailureLog::Report overload =
        Overload.EndPeriod(refused - std::exchange(RefusedWhenReported, refused));
    if (overload.Started)
        log.Warn("The view's body went through more than {} tilted links before being drawn past the first; the view "
                 "comes upright at once",
                 LeanFollower::kMostCrossings);
    if (overload.Ended)
        log.Warn("The view follows its body through tilted links again after {} frames over the limit, {} crossings "
                 "drawn upright at once",
                 overload.Ended->Periods, overload.Ended->Failures);
}
