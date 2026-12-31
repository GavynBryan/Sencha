#include <movement/HeldMotionStep.h>

#include <app/GameContexts.h>
#include <core/hash/SplitMix64.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <movement/HeldMotionHistory.h>
#include <movement/HeldMotionKinds.h>
#include <movement/LocomotionMode.h>
#include <movement/LocomotionStep.h>
#include <world/GravityFrame.h>
#include <world/SimulationTimeline.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <optional>

namespace
{
constexpr float kReelArrivedMetres = 0.01f;

void Force(MotionAxisOverride& overrides, Vec3d velocity, Vec3d up, bool vertical)
{
    const float along = velocity.Dot(up);
    overrides.PlanarVelocity = velocity - up * along;
    overrides.HasPlanar = true;
    overrides.ForcedPlanar = true;
    if (!vertical)
        return;
    overrides.UpVelocity = along;
    overrides.HasUp = true;
    overrides.ForcedUp = true;
}

bool Spent(const MotionBurstProgress& progress, std::size_t entry) { return (progress.SpentBits & (1u << entry)) != 0; }

bool HeldNow(const MotionBursts& bursts, std::uint64_t hold)
{
    return std::ranges::any_of(bursts.Slots,
                               [&](const MotionBurst& burst) { return burst.Owner.IsSet() && burst.Hold == hold; });
}

// The entry that tracks `hold`: its own, or else one no burst holds now, begun afresh.
std::size_t EntryFor(MotionBurstProgress& progress, const MotionBursts& bursts, std::uint64_t hold)
{
    auto& holds = progress.Holds.Values;
    if (const auto* own = std::ranges::find(holds, hold); own != std::end(holds))
        return static_cast<std::size_t>(own - std::begin(holds));
    // There is always one: an entry per slot, and this burst's slot has none.
    const auto* free = std::ranges::find_if(holds, [&](std::uint64_t kept) { return !HeldNow(bursts, kept); });
    const std::size_t entry =
        free != std::end(holds) ? static_cast<std::size_t>(free - std::begin(holds)) : kMotionBurstCapacity - 1;
    holds[entry] = hold;
    progress.Seconds.Values[entry] = 0.0f;
    progress.SpentBits = static_cast<std::uint8_t>(progress.SpentBits & ~(1u << entry));
    return entry;
}

const MotionBurstProgress* BurstProgressOf(const World& world, EntityId character)
{
    return world.IsRegistered<MotionBurstProgress>() ? world.TryGet<MotionBurstProgress>(character) : nullptr;
}

bool BurstSpent(const World& world, EntityId character, const MotionBurst& burst)
{
    const MotionBurstProgress* progress = BurstProgressOf(world, character);
    if (progress == nullptr)
        return false;
    const auto& holds = progress->Holds.Values;
    const auto* entry = std::ranges::find(holds, burst.Hold);
    return entry != std::end(holds) && Spent(*progress, static_cast<std::size_t>(entry - std::begin(holds)));
}

// The live bursts' velocities, summed, for as long as each has time left.
void StepBursts(const HeldMotionStepInput& step)
{
    World& world = step.Entities;
    const MotionBursts* bursts = std::as_const(world).TryGet<MotionBursts>(step.Character);
    if (bursts == nullptr
        || std::ranges::none_of(bursts->Slots, [](const MotionBurst& burst) { return burst.Owner.IsSet(); }))
        return;
    MotionBurstProgress* progress = world.TryGet<MotionBurstProgress>(step.Character);
    if (progress == nullptr)
        return;
    Vec3d sum = Vec3d::Zero();
    bool any = false;
    bool rises = false;
    for (const MotionBurst& burst : bursts->Slots)
    {
        if (!burst.Owner.IsSet())
            continue;
        const std::size_t entry = EntryFor(*progress, *bursts, burst.Hold);
        if (Spent(*progress, entry))
            continue;
        sum = sum + burst.Velocity;
        any = true;
        rises = rises || burst.Rises;
        if (!burst.Expires)
            continue;
        float& ran = progress->Seconds.Values[entry];
        ran += step.Seconds;
        // A whole number of steps lands within rounding of its time, and has ended there.
        if (burst.Seconds - ran <= step.Seconds * 1e-3f)
            progress->SpentBits = static_cast<std::uint8_t>(progress->SpentBits | (1u << entry));
    }
    if (any)
        Force(step.Overrides, sum, step.Up, rises);
}

// A leash is a rope from its owner, and goes with either end.
bool Cut(const World& world, const Tether& leash)
{
    return leash.Owner.IsSet() && (!world.IsAlive(leash.Owner.Entity) || AnchorGone(world, leash));
}

// From the character to where `tether` holds it.
std::optional<Vec3d> ToAnchor(const World& world, const Vec3d& from, const Tether& tether)
{
    if (!tether.Anchor.IsValid())
        return tether.Point - from;
    const LocalTransform* followed = world.TryGet<LocalTransform>(tether.Anchor);
    return followed != nullptr ? std::optional(followed->Value.Position - from) : std::nullopt;
}

// Pulls toward the anchor once past the rope's length; true when a reel arrives.
bool Pull(const Tether& tether, const Vec3d& toAnchor, MotionAxisOverride& overrides, float dt, Vec3d up)
{
    const float distance = toAnchor.Magnitude();
    if (tether.Arrives && distance <= tether.Length + kReelArrivedMetres)
    {
        // The last step's pull is still the character's velocity: one forced
        // stop, so letting go here drops it rather than throwing it.
        Force(overrides, Vec3d::Zero(), up, true);
        return true;
    }
    if (distance <= tether.Length || tether.Speed <= 0.0f || dt <= 0.0f)
        return false;
    // Never past taut in one step, so the character arrives at the rope's length.
    const float speed = std::min(tether.Speed, (distance - tether.Length) / dt);
    Force(overrides, toAnchor * (speed / distance), up, true);
    return false;
}

const TetherProgress* TetherProgressOf(const World& world, EntityId character)
{
    return world.IsRegistered<TetherProgress>() ? world.TryGet<TetherProgress>(character) : nullptr;
}

bool Arrived(const World& world, EntityId character, const Tether& active)
{
    const TetherProgress* progress = TetherProgressOf(world, character);
    return progress != nullptr && progress->Hold == active.Hold && progress->Arrived;
}

// Whether the active tether still pulls: held, its anchor there, and not a reel that has arrived.
bool Pulling(const World& world, EntityId character, const Tether& active)
{
    return active.Owner.IsSet() && !AnchorGone(world, active) && !Arrived(world, character, active);
}

// The active tether's pull or, with none, the tightest leash's.
void StepTethers(const HeldMotionStepInput& step)
{
    World& world = step.Entities;
    const World& reader = world;
    const TetherSession* session = reader.TryGet<TetherSession>(step.Character);
    const LocalTransform* self = reader.TryGet<LocalTransform>(step.Character);
    if (session == nullptr || self == nullptr)
        return;
    const Tether& active = session->Active;
    if (Pulling(reader, step.Character, active))
    {
        TetherProgress* progress = world.TryGet<TetherProgress>(step.Character);
        if (progress != nullptr && progress->Hold != active.Hold)
            *progress = TetherProgress{ .Hold = active.Hold };
        const std::optional<Vec3d> offset = ToAnchor(reader, self->Value.Position, active);
        if (offset && Pull(active, *offset, step.Overrides, step.Seconds, step.Up) && progress != nullptr)
            progress->Arrived = true;
        return;
    }
    const Tether* tightest = nullptr;
    Vec3d toAnchor;
    float most = 0.0f;
    for (const Tether& leash : session->Leashes)
    {
        const std::optional<Vec3d> offset =
            leash.Owner.IsSet() && !Cut(reader, leash) ? ToAnchor(reader, self->Value.Position, leash) : std::nullopt;
        const float over = offset ? offset->Magnitude() - leash.Length : 0.0f;
        if (over <= most)
            continue;
        most = over;
        toAnchor = *offset;
        tightest = &leash;
    }
    if (tightest != nullptr)
        (void)Pull(*tightest, toAnchor, step.Overrides, step.Seconds, step.Up);
}

const TetherSession* ReadSession(const World& world, EntityId character)
{
    return world.IsRegistered<TetherSession>() ? world.TryGet<TetherSession>(character) : nullptr;
}

// A burst whose time is up, an arrived reel and a cut leash hold nothing more.
void LetGoOfFinishedBursts(World& world, EntityId character)
{
    const MotionBursts* bursts =
        world.IsRegistered<MotionBursts>() ? std::as_const(world).TryGet<MotionBursts>(character) : nullptr;
    if (bursts == nullptr)
        return;
    for (std::size_t slot = 0; slot < kMotionBurstCapacity; ++slot)
        if (bursts->Slots[slot].Owner.IsSet() && BurstSpent(world, character, bursts->Slots[slot]))
            world.TryGet<MotionBursts>(character)->Slots[slot] = {};
}

void LetGoOfFinishedTethers(World& world, EntityId character)
{
    const TetherSession* session = ReadSession(world, character);
    if (session == nullptr)
        return;
    if (session->Active.Owner.IsSet() && Arrived(world, character, session->Active))
        world.TryGet<TetherSession>(character)->Active = {};
    for (std::size_t slot = 0; slot < kLeashCapacity; ++slot)
        if (Cut(world, session->Leashes[slot]))
            world.TryGet<TetherSession>(character)->Leashes[slot] = {};
}

// A burst the authority's progress has no entry for runs on from the client's own entry.
void KeepOwnBurstProgress(World& world, EntityId character, const void* ownProgress)
{
    const World& reader = world;
    const MotionBursts* bursts = reader.TryGet<MotionBursts>(character);
    const MotionBurstProgress* sent = reader.TryGet<MotionBurstProgress>(character);
    if (bursts == nullptr || sent == nullptr)
        return;
    MotionBurstProgress own;
    std::memcpy(&own, ownProgress, sizeof own);
    for (const MotionBurst& burst : bursts->Slots)
    {
        const auto& ownHolds = own.Holds.Values;
        const auto* mine = std::ranges::find(ownHolds, burst.Hold);
        if (!burst.Owner.IsSet() || mine == std::end(ownHolds)
            || std::ranges::find(sent->Holds.Values, burst.Hold) != std::end(sent->Holds.Values))
            continue;
        const auto from = static_cast<std::size_t>(mine - std::begin(ownHolds));
        MotionBurstProgress& progress = *world.TryGet<MotionBurstProgress>(character);
        const std::size_t to = EntryFor(progress, *bursts, burst.Hold);
        progress.Seconds.Values[to] = own.Seconds.Values[from];
        if (Spent(own, from))
            progress.SpentBits = static_cast<std::uint8_t>(progress.SpentBits | (1u << to));
    }
}

// So does the active tether, when the authority's progress is of another.
void KeepOwnTetherProgress(World& world, EntityId character, const void* ownProgress)
{
    const World& reader = world;
    const TetherSession* session = reader.TryGet<TetherSession>(character);
    const TetherProgress* sent = reader.TryGet<TetherProgress>(character);
    if (session == nullptr || sent == nullptr)
        return;
    TetherProgress own;
    std::memcpy(&own, ownProgress, sizeof own);
    const Tether& active = session->Active;
    if (active.Owner.IsSet() && sent->Hold != active.Hold && own.Hold == active.Hold)
        *world.TryGet<TetherProgress>(character) = own;
}
} // namespace

std::uint64_t HeldMotionHold(const LeaseOwner& owner, std::uint64_t tick)
{
    std::uint64_t state = owner.Key ^ (tick * 0xD1B54A32D192ED03ull);
    const std::uint64_t hold = SplitMix64(state);
    return hold != 0 ? hold : 1;
}

bool AnchorGone(const World& world, const Tether& tether)
{
    return tether.Anchor.IsValid() && !world.IsAlive(tether.Anchor);
}

bool HoldsMotion(const MotionBursts& bursts, const TetherSession& tether)
{
    return tether.Active.Owner.IsSet()
        || std::ranges::any_of(tether.Leashes, [](const Tether& leash) { return leash.Owner.IsSet(); })
        || std::ranges::any_of(bursts.Slots, [](const MotionBurst& burst) { return burst.Owner.IsSet(); });
}

void InstallHeldMotion(World& world)
{
    HeldMotionKinds& kinds = world.EnsureResource<HeldMotionKinds>();
    if (kinds.All().empty())
    {
        kinds.Add({ .Name = "movement.burst",
                    .Holds = ResolveComponentTypeId<MotionBursts>(),
                    .Progress = ResolveComponentTypeId<MotionBurstProgress>(),
                    .Step = &StepBursts,
                    .LetGoOfFinished = &LetGoOfFinishedBursts,
                    .KeepOwnProgress = &KeepOwnBurstProgress });
        kinds.Add({ .Name = "movement.tether",
                    .Holds = ResolveComponentTypeId<TetherSession>(),
                    .Progress = ResolveComponentTypeId<TetherProgress>(),
                    .Step = &StepTethers,
                    .LetGoOfFinished = &LetGoOfFinishedTethers,
                    .KeepOwnProgress = &KeepOwnTetherProgress });
    }
    (void)world.EnsureResource<HeldMotionHistory>();
}

void StepHeldMotion(World& world, EntityId entity, MotionAxisOverride& overrides, float dt, Vec3d up)
{
    const HeldMotionKinds* kinds = world.TryGetResource<HeldMotionKinds>();
    if (kinds == nullptr)
        return;
    const HeldMotionStepInput step{
        .Entities = world, .Character = entity, .Overrides = overrides, .Seconds = dt, .Up = up
    };
    for (const HeldMotionKind& kind : kinds->All())
        kind.Step(step);
}

void LetGoOfFinishedHeldMotion(World& world, EntityId character)
{
    if (const HeldMotionKinds* kinds = world.TryGetResource<HeldMotionKinds>())
        for (const HeldMotionKind& kind : kinds->All())
            kind.LetGoOfFinished(world, character);
}

bool HoldLeash(World& world, EntityId character, const Tether& leash)
{
    if (ReadSession(world, character) == nullptr)
        return false;
    TetherSession* session = world.TryGet<TetherSession>(character);
    auto slot = std::ranges::find(session->Leashes, leash.Owner, &Tether::Owner);
    if (slot == std::end(session->Leashes))
        slot = std::ranges::find(session->Leashes, LeaseOwner{}, &Tether::Owner);
    if (slot == std::end(session->Leashes))
        return false;
    *slot = leash;
    return true;
}

void ReleaseLeash(World& world, EntityId character, const LeaseOwner& owner)
{
    // Read first, so letting go of nothing marks no column changed.
    const TetherSession* held = ReadSession(world, character);
    if (held == nullptr || std::ranges::find(held->Leashes, owner, &Tether::Owner) == std::end(held->Leashes))
        return;
    TetherSession* session = world.TryGet<TetherSession>(character);
    *std::ranges::find(session->Leashes, owner, &Tether::Owner) = {};
}

void HeldMotionSystem::FixedLogic(FixedLogicContext& ctx)
{
    StepImpl(ctx.Entities, &ctx.Partitions, static_cast<float>(ctx.Time.DeltaSeconds), ctx.Time.TickIndex);
}

void HeldMotionSystem::Step(World& world, float dt, std::uint64_t tick) { StepImpl(world, nullptr, dt, tick); }

void HeldMotionSystem::StepImpl(World& world, const StoragePartitionSet* partitions, float dt, std::uint64_t tick)
{
    if (LastWorld != &world)
    {
        Characters.reset();
        LastWorld = &world;
    }
    if (!Characters)
        Characters.emplace(world);
    // What holds the character this World predicts, before anything steps it, for a correction to replay with.
    const PredictedSimulation* predicted = world.TryGetResource<PredictedSimulation>();
    HeldMotionHistory* history = world.TryGetResource<HeldMotionHistory>();
    if (predicted != nullptr && history != nullptr && world.IsAlive(predicted->Entity))
        history->Record(world, predicted->Entity, SimulationTickOf(world, predicted->Entity, tick));
    // Read first, so the many characters holding nothing mark no column changed.
    Held.clear();
    const auto visit = [&](auto& view) {
        const auto bursts = view.template Read<MotionBursts>();
        const auto tethers = view.template Read<TetherSession>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            if (HoldsMotion(bursts[row], tethers[row]))
                Held.push_back(view.Entity(row));
    };
    if (partitions != nullptr)
        Characters->ForEachChunkIn(*partitions, visit);
    else
        Characters->ForEachChunk(visit);
    for (const EntityId character : Held)
    {
        MotionAxisOverride* overrides = world.TryGet<MotionAxisOverride>(character);
        const LocomotionOutput* locomotion = static_cast<const World&>(world).TryGet<LocomotionOutput>(character);
        if (overrides == nullptr)
            continue;
        const Vec3d answered = locomotion != nullptr ? locomotion->UpAxis : Vec3d::Zero();
        StepHeldMotion(world, character, *overrides, dt, UnitUpOr(answered, UpOf(world, character)));
        LetGoOfFinishedHeldMotion(world, character);
    }
}
