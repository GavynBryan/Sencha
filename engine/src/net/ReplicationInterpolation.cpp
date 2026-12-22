#include <net/ReplicationInterpolation.h>

#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/relocation/Relocation.h>
#include <world/transform/TransformHistory.h>

#include <algorithm>
#include <utility>

bool ReplicationInterpolation::InterceptsPose(ComponentTypeId type) const
{
    return Enabled && type == ResolveComponentTypeId<LocalTransform>();
}

bool ReplicationInterpolation::InterceptsSerial(ComponentTypeId type) const
{
    return Enabled && type == ResolveComponentTypeId<RelocationSerial>();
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

    track.Samples[at] = Sample{ authorityTick, pose, track.AuthoritativeSerial, true };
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

void ReplicationInterpolation::CommitSerial(EntityId entity, const RelocationSerial& serial)
{
    if (!entity.IsValid())
        return;
    Track& track = Entities[entity];
    track.AuthoritativeSerial = serial;
    track.SeenSerial = true;
}

const RelocationSerial* ReplicationInterpolation::TryAuthoritativeSerial(EntityId entity) const
{
    const auto it = Entities.find(entity);
    if (it == Entities.end() || !it->second.SeenSerial)
        return nullptr;
    return &it->second.AuthoritativeSerial;
}

const void* ReplicationInterpolation::TryAuthoritativeBytes(EntityId entity, ComponentTypeId type) const
{
    if (InterceptsPose(type))
        return TryAuthoritative(entity);
    if (InterceptsSerial(type))
        return TryAuthoritativeSerial(entity);
    return nullptr;
}

std::optional<ReplicationInterpolation::PresentedPose> ReplicationInterpolation::Present(
    EntityId entity, std::uint64_t presentTick)
{
    const auto it = Entities.find(entity);
    if (it == Entities.end() || it->second.Count == 0)
        return std::nullopt;

    Track& track = it->second;
    const bool first = !std::exchange(track.Presented, true);
    const auto shown = [first](const LocalTransform& pose, const RelocationSerial& relocated) {
        return PresentedPose{ pose, relocated.Value, relocated.LeanTurn, first };
    };
    ++ResolvedTicks;

    // Before anything held. The entity has not been seen this early, so the
    // oldest pose is the whole truth about where it was.
    if (presentTick <= track.Samples[0].Tick)
    {
        ++HeldTicks;
        return shown(track.Samples[0].Pose, track.Samples[0].Relocated);
    }

    // Past everything held: the stream is further behind than the delay allows
    // for. Hold rather than guess -- an extrapolated pose has to be taken back,
    // and taking it back is a snap in the opposite direction.
    const Sample& newest = track.Samples[track.Count - 1];
    if (presentTick >= newest.Tick)
    {
        ++HeldTicks;
        return shown(newest.Pose, newest.Relocated);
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

        if (before.Relocated.Value != after.Relocated.Value)
        {
            ++HeldTicks;
            ++RelocationHeldTicks;
            const Sample& reached = presentTick == after.Tick ? after : before;
            return shown(reached.Pose, reached.Relocated);
        }

        const auto span = static_cast<double>(after.Tick - before.Tick);
        const auto into = static_cast<double>(presentTick - before.Tick);
        const float alpha =
            span <= 0.0 ? 0.0f : static_cast<float>(std::clamp(into / span, 0.0, 1.0));

        ++InterpolatedTicks;
        LocalTransform blended;
        blended.Value =
            Transform3f::Interpolate(before.Pose.Value, after.Pose.Value, alpha);
        return shown(blended, after.Relocated);
    }

    ++HeldTicks;
    return shown(newest.Pose, newest.Relocated);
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
void ReplicationInterpolationSystem::HandToPrediction(World& world, EntityId entity)
{
    if (!world.IsAlive(entity))
        return;
    const RelocationSerial* authoritative = Interpolation->TryAuthoritativeSerial(entity);
    RelocationSerial* held = world.IsRegistered<RelocationSerial>() ? world.TryGet<RelocationSerial>(entity) : nullptr;
    if (authoritative == nullptr || held == nullptr || held->Value == authoritative->Value)
        return;
    RequestTransformHistorySnapForSerial(world, entity);
    *held = *authoritative;
    const LocalTransform* pose = Interpolation->TryAuthoritative(entity);
    if (LocalTransform* drawn = world.TryGet<LocalTransform>(entity); pose != nullptr && drawn != nullptr)
        *drawn = *pose;
}

void ReplicationInterpolationSystem::Draw(World& world, EntityId entity,
                                          const ReplicationInterpolation::PresentedPose& presented)
{
    Quatf rotationBefore = presented.Pose.Value.Rotation;
    if (LocalTransform* local = world.TryGet<LocalTransform>(entity))
    {
        rotationBefore = local->Value.Rotation;
        *local = presented.Pose;
    }
    // A change of the presented serial is a move drawn without a blend.
    const RelocationSerial* serial =
        world.IsRegistered<RelocationSerial>() ? std::as_const(world).TryGet<RelocationSerial>(entity) : nullptr;
    if (serial == nullptr || serial->Value == presented.Serial)
        return;
    const bool isNextMoveDrawn = !presented.FirstPresented && presented.Serial == serial->Value + 1;
    RequestTransformHistorySnapForSerial(world, entity);
    *world.TryGet<RelocationSerial>(entity) = { .Value = presented.Serial, .LeanTurn = presented.LeanTurn };
    // A body kept standing stands along world up, so a lean of its own that tilts it tilts it in the world.
    if (isNextMoveDrawn && !KeepsWorldUp(presented.LeanTurn))
        RecordMirroredCrossing(world, { .Entity = entity,
                                        .Serial = presented.Serial,
                                        .LeanTurn = presented.LeanTurn,
                                        .RotationBefore = rotationBefore,
                                        .RotationAfter = presented.Pose.Value.Rotation });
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

        Draw(ctx.Entities, entity, *presented);
    }
}
