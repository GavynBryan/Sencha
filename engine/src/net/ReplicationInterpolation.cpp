#include <net/ReplicationInterpolation.h>

#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>
#include <net/ReplicationSchemas.h>
#include <world/relocation/Relocation.h>
#include <world/transform/DerivedTransform.h>
#include <world/transform/TransformHistory.h>

#include <algorithm>
#include <utility>

static_assert(kLeanTurnRange == kNetRotationRange && kLeanTurnBits == kNetRotationBits,
              "a mirrored body's lean is sent as finely as the pose it is drawn on");

namespace
{
void WriteLocalPose(World& world, EntityId entity, const LocalTransform& pose)
{
    if (LocalTransform* local = world.TryGet<LocalTransform>(entity))
        *local = pose;
}

void WriteGravityFrame(World& world, EntityId entity, const GravityFrame& frame)
{
    // Read as const, for the reason the serial is below.
    const GravityFrame* held = std::as_const(world).TryGetIfRegistered<GravityFrame>(entity);
    if (held != nullptr && !SameFrameBytes(*held, frame))
        *world.TryGet<GravityFrame>(entity) = frame;
}

// A body kept standing stands along world up, so a lean of its own that tilts it tilts it in the world.
void RecordCrossingIfTilted(World& world, EntityId entity, const RelocationSerial& serial, const Quatf& rotationBefore)
{
    if (KeepsWorldUp(serial.LeanTurn))
        return;
    RecordMirroredCrossing(world, { .Entity = entity,
                                    .Serial = serial.Value,
                                    .LeanTurn = serial.LeanTurn,
                                    .RotationBefore = rotationBefore,
                                    .RotationAfter = ComposeWorldTransform(world, entity).Rotation });
}

void WriteSerialAndPose(World& world, EntityId entity, const ReplicationInterpolation::PresentedPose& presented)
{
    const RelocationSerial& serial = presented.With.Serial;
    // Read as const, since mutable access marks the serial changed on every tick.
    const RelocationSerial* drawn = std::as_const(world).TryGetIfRegistered<RelocationSerial>(entity);
    if (drawn == nullptr || drawn->Value == serial.Value)
    {
        WriteLocalPose(world, entity, presented.Pose);
        return;
    }
    const bool sawExactlyOneMove = !presented.FirstOfTrack && serial.Value == drawn->Value + 1;
    const Quatf rotationBefore = ComposeWorldTransform(world, entity).Rotation;
    WriteLocalPose(world, entity, presented.Pose);
    // A change of the presented serial is a move drawn without a blend.
    RequestTransformHistorySnapForSerial(world, entity);
    *world.TryGet<RelocationSerial>(entity) = serial;
    if (sawExactlyOneMove)
        RecordCrossingIfTilted(world, entity, serial, rotationBefore);
}

void WritePresentedPose(World& world, EntityId entity, const ReplicationInterpolation::PresentedPose& presented)
{
    // Before the serial, so what answers a crossing finds the body already falling as it does past the link.
    WriteGravityFrame(world, entity, presented.With.Frame);
    WriteSerialAndPose(world, entity, presented);
}

// Null for a type that is no companion.
const void* CompanionBytes(const PoseCompanions& companions, ComponentTypeId type)
{
    if (type == ResolveComponentTypeId<RelocationSerial>())
        return &companions.Serial;
    if (type == ResolveComponentTypeId<GravityFrame>())
        return &companions.Frame;
    return nullptr;
}
} // namespace

bool ReplicationInterpolation::InterceptsPose(ComponentTypeId type) const
{
    return Enabled && type == ResolveComponentTypeId<LocalTransform>();
}

bool ReplicationInterpolation::Intercepts(ComponentTypeId type) const
{
    return InterceptsPose(type) || (Enabled && CompanionBytes(PoseCompanions{}, type) != nullptr);
}

void ReplicationInterpolation::Record(EntityId entity, std::uint64_t authorityTick,
                                      const LocalTransform& pose)
{
    if (!entity.IsValid())
        return;

    Track& track = Entities[entity];

    // The stream repeats itself: a tick already held has already been told, and
    // a second copy of it says nothing new.
    for (std::size_t index = 0; index < track.Count; ++index)
    {
        if (track.Samples[index].Tick == authorityTick)
            return;
    }

    // Older than everything held, with no room to keep it. Presentation has
    // already passed this tick, so it is history rather than a sample.
    if (track.Count == kSamples && authorityTick < track.Samples[0].Tick)
        return;

    if (track.Count == kSamples)
    {
        // Drop the oldest: the window moves forward, and a sample behind the
        // presented tick can no longer bracket it.
        std::move(track.Samples.begin() + 1, track.Samples.end(),
                  track.Samples.begin());
        --track.Count;
    }

    // Sorted insert. Datagrams arrive in order almost always, so this walks off
    // the end immediately; when one overtakes another it goes where it belongs
    // rather than making the window unsorted.
    std::size_t at = track.Count;
    while (at > 0 && track.Samples[at - 1].Tick > authorityTick)
    {
        track.Samples[at] = track.Samples[at - 1];
        --at;
    }

    track.Samples[at] = Sample{ authorityTick, pose, track.Companions, true };
    ++track.Count;
}

const LocalTransform* ReplicationInterpolation::TryAuthoritative(
    EntityId entity) const
{
    const auto it = Entities.find(entity);
    if (it == Entities.end() || !it->second.SeenAuthority)
        return nullptr;
    return &it->second.Authoritative;
}

void ReplicationInterpolation::Commit(EntityId entity,
                                      std::uint64_t authorityTick,
                                      const LocalTransform& pose)
{
    if (!entity.IsValid())
        return;

    Track& track = Entities[entity];
    track.Authoritative = pose;
    track.SeenAuthority = true;
    Record(entity, authorityTick, pose);
}

void ReplicationInterpolation::CommitCompanions(EntityId entity, const PoseCompanions& companions)
{
    if (!entity.IsValid())
        return;
    Track& track = Entities[entity];
    track.Companions = companions;
    track.SeenCompanions = true;
}

const PoseCompanions* ReplicationInterpolation::TryAuthoritativeCompanions(EntityId entity) const
{
    const auto it = Entities.find(entity);
    if (it == Entities.end() || !it->second.SeenCompanions)
        return nullptr;
    return &it->second.Companions;
}

const void* ReplicationInterpolation::TryAuthoritativeBytes(EntityId entity, ComponentTypeId type) const
{
    if (InterceptsPose(type))
        return TryAuthoritative(entity);
    const PoseCompanions* companions = Enabled ? TryAuthoritativeCompanions(entity) : nullptr;
    return companions != nullptr ? CompanionBytes(*companions, type) : nullptr;
}

std::optional<ReplicationInterpolation::PresentedPose> ReplicationInterpolation::Present(
    EntityId entity, std::uint64_t presentTick)
{
    const auto it = Entities.find(entity);
    if (it == Entities.end() || it->second.Count == 0)
        return std::nullopt;

    Track& track = it->second;
    const bool firstOfTrack = !std::exchange(track.PresentedBefore, true);
    const auto shown = [firstOfTrack](const Sample& sample) {
        return PresentedPose{ sample.Pose, sample.With, firstOfTrack };
    };
    ++ResolvedTicks;

    // Before anything held. The entity has not been seen this early, so the
    // oldest pose is the whole truth about where it was.
    if (presentTick <= track.Samples[0].Tick)
    {
        ++HeldTicks;
        return shown(track.Samples[0]);
    }

    // Past everything held: the stream is further behind than the delay allows
    // for. Hold rather than guess -- an extrapolated pose has to be taken back,
    // and taking it back is a snap in the opposite direction.
    const Sample& newest = track.Samples[track.Count - 1];
    if (presentTick >= newest.Tick)
    {
        ++HeldTicks;
        return shown(newest);
    }

    // Bracketed. The samples either side describe the path through whatever
    // ticks between them never arrived, which is what makes a lost snapshot
    // cost nothing visible.
    for (std::size_t index = track.Count - 1; index > 0; --index)
    {
        const Sample& before = track.Samples[index - 1];
        const Sample& after = track.Samples[index];
        if (presentTick < before.Tick || presentTick > after.Tick)
            continue;

        const Sample& reached = presentTick == after.Tick ? after : before;
        if (before.With.Serial.Value != after.With.Serial.Value)
        {
            ++HeldTicks;
            ++RelocationHeldTicks;
            return shown(reached);
        }

        const auto span = static_cast<double>(after.Tick - before.Tick);
        const auto into = static_cast<double>(presentTick - before.Tick);
        const float alpha =
            span <= 0.0 ? 0.0f : static_cast<float>(std::clamp(into / span, 0.0, 1.0));

        ++InterpolatedTicks;
        PresentedPose blended = shown(reached);
        blended.Pose.Value =
            Transform3f::Interpolate(before.Pose.Value, after.Pose.Value, alpha);
        return blended;
    }

    ++HeldTicks;
    return shown(newest);
}

void ReplicationInterpolation::Tracked(std::vector<EntityId>& out) const
{
    out.clear();
    out.reserve(Entities.size());
    for (const auto& [entity, track] : Entities)
        out.push_back(entity);
}

void ReplicationInterpolation::Forget(EntityId entity)
{
    Entities.erase(entity);
}

void ReplicationInterpolation::Reset()
{
    Entities.clear();
    ResolvedTicks = 0;
    HeldTicks = 0;
    InterpolatedTicks = 0;
    RelocationHeldTicks = 0;
}

std::uint64_t ReplicationInterpolation::PresentedAuthorityTick(const NetTickEstimator& clock,
                                                              std::uint64_t localTick) const
{
    if (!clock.HasEstimate())
        return 0;
    const std::uint64_t authorityNow = clock.AuthorityTickAt(localTick);
    // Flight is how long a datagram takes; the interval is how long the newest
    // sample had already been waiting before one was sent; the margin is what
    // is left over for jitter.
    const auto behind = static_cast<std::uint64_t>(clock.FlightTicks()) + PresentationLagTicks();
    return authorityNow > behind ? authorityNow - behind : 0;
}

// A drawn serial that lags the authority's is handed over with its pose: a
// predicted pawn is not sent its serial again until it changes.
void ReplicationInterpolationSystem::HandSerialToPrediction(World& world, EntityId entity,
                                                            const RelocationSerial& authoritative)
{
    RelocationSerial* held = world.IsRegistered<RelocationSerial>() ? world.TryGet<RelocationSerial>(entity) : nullptr;
    if (held == nullptr || held->Value == authoritative.Value)
        return;
    RequestTransformHistorySnapForSerial(world, entity);
    *held = authoritative;
    const LocalTransform* pose = Interpolation->TryAuthoritative(entity);
    if (LocalTransform* drawn = world.TryGet<LocalTransform>(entity); pose != nullptr && drawn != nullptr)
        *drawn = *pose;
}

// Before the pawn's first predicted tick, so nothing of its own is lost. A component the prediction has heard
// about since is newer than the track, and the correction that brought it is already on the pawn.
void ReplicationInterpolationSystem::HandToPrediction(World& world, EntityId entity)
{
    const PoseCompanions* companions = Interpolation->TryAuthoritativeCompanions(entity);
    if (companions == nullptr || !world.IsAlive(entity))
        return;
    if (!Prediction->HasAuthoritativeState(ResolveComponentTypeId<RelocationSerial>()))
        HandSerialToPrediction(world, entity, companions->Serial);
    if (!Prediction->HasAuthoritativeState(ResolveComponentTypeId<GravityFrame>()))
        WriteGravityFrame(world, entity, companions->Frame);
}

void ReplicationInterpolationSystem::FixedLogic(FixedLogicContext& ctx)
{
    if (Interpolation == nullptr || Prediction == nullptr || Clock == nullptr)
        return;
    if (!Interpolation->IsEnabled() || Interpolation->TrackedCount() == 0)
        return;
    // Without a shared clock there is no name for the tick to present, and the
    // poses held are stamped in a numbering this machine cannot place.
    if (!Clock->HasEstimate())
        return;

    const std::uint64_t present = Interpolation->PresentedAuthorityTick(*Clock, ctx.Time.TickIndex);

    Interpolation->Tracked(Scratch);
    for (const EntityId entity : Scratch)
    {
        // The pawn this machine simulates for itself answers to the predictor,
        // which is arguing with the authority about this exact component. Two
        // writers would fight every tick. Dropped rather than skipped so the
        // poses do not sit there for the life of the session; if it ever stops
        // being predicted, the next snapshot starts the track again.
        if (Prediction->Predicts(entity))
        {
            HandToPrediction(ctx.Entities, entity);
            Interpolation->Forget(entity);
            continue;
        }

        if (!ctx.Entities.IsAlive(entity))
        {
            Interpolation->Forget(entity);
            continue;
        }

        const std::optional<ReplicationInterpolation::PresentedPose> presented =
            Interpolation->Present(entity, present);
        if (!presented.has_value())
            continue;

        WritePresentedPose(ctx.Entities, entity, *presented);
    }
}
