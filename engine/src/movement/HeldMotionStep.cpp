#include <movement/HeldMotionStep.h>

#include <app/GameContexts.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <movement/LocomotionMode.h>
#include <movement/LocomotionStep.h>
#include <world/GravityFrame.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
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

void StepBursts(World& world, MotionBursts& bursts, MotionAxisOverride& overrides, float dt, Vec3d up)
{
    Vec3d sum = Vec3d::Zero();
    bool any = false;
    bool rises = false;
    for (MotionBurst& burst : bursts.Slots)
    {
        if (!burst.Owner.IsSet())
            continue;
        if (!world.IsAlive(burst.Owner.Entity))
        {
            burst = {};
            continue;
        }
        sum = sum + burst.Velocity;
        any = true;
        rises = rises || burst.Rises;
        if (burst.Expires)
        {
            burst.RemainingSeconds -= dt;
            // A whole number of steps lands within rounding of zero, and has ended there.
            if (burst.RemainingSeconds <= dt * 1e-3f)
                burst = {};
        }
    }
    if (any)
        Force(overrides, sum, up, rises);
}

void EndIfAbandoned(const World& world, Tether& tether)
{
    if (tether.Owner.IsSet()
        && (!world.IsAlive(tether.Owner.Entity) || (tether.Anchor.IsValid() && !world.IsAlive(tether.Anchor))))
        tether = {};
}

// From the character to where `tether` holds it.
std::optional<Vec3d> ToAnchor(const World& world, const Vec3d& from, const Tether& tether)
{
    if (!tether.Anchor.IsValid())
        return tether.Point - from;
    const LocalTransform* followed = world.TryGet<LocalTransform>(tether.Anchor);
    return followed != nullptr ? std::optional(followed->Value.Position - from) : std::nullopt;
}

void Pull(Tether& tether, const Vec3d& toAnchor, MotionAxisOverride& overrides, float dt, Vec3d up)
{
    const float distance = toAnchor.Magnitude();
    if (tether.Arrives && distance <= tether.Length + kReelArrivedMetres)
    {
        // The last step's pull is still the character's velocity: one forced
        // stop, so letting go here drops it rather than throwing it.
        Force(overrides, Vec3d::Zero(), up, true);
        tether = {};
        return;
    }
    if (distance <= tether.Length || tether.Speed <= 0.0f || dt <= 0.0f)
        return;
    // Never past taut in one step, so the character arrives at the rope's length.
    const float speed = std::min(tether.Speed, (distance - tether.Length) / dt);
    Force(overrides, toAnchor * (speed / distance), up, true);
}

void StepTethers(const World& world, EntityId entity, TetherSession& session, MotionAxisOverride& overrides, float dt,
                 Vec3d up)
{
    EndIfAbandoned(world, session.Active);
    for (Tether& leash : session.Leashes)
        EndIfAbandoned(world, leash);
    const LocalTransform* self = world.TryGet<LocalTransform>(entity);
    if (self == nullptr)
        return;
    if (session.Active.Owner.IsSet())
    {
        if (const std::optional<Vec3d> offset = ToAnchor(world, self->Value.Position, session.Active))
            Pull(session.Active, *offset, overrides, dt, up);
        return;
    }
    Tether* tightest = nullptr;
    Vec3d toAnchor;
    float most = 0.0f;
    for (Tether& leash : session.Leashes)
    {
        const std::optional<Vec3d> offset =
            leash.Owner.IsSet() ? ToAnchor(world, self->Value.Position, leash) : std::nullopt;
        const float over = offset ? offset->Magnitude() - leash.Length : 0.0f;
        if (over <= most)
            continue;
        most = over;
        toAnchor = *offset;
        tightest = &leash;
    }
    if (tightest != nullptr)
        Pull(*tightest, toAnchor, overrides, dt, up);
}

const TetherSession* ReadSession(const World& world, EntityId character)
{
    return world.IsRegistered<TetherSession>() ? world.TryGet<TetherSession>(character) : nullptr;
}
} // namespace

bool HoldsMotion(const MotionBursts& bursts, const TetherSession& tether)
{
    return tether.Active.Owner.IsSet()
        || std::ranges::any_of(tether.Leashes, [](const Tether& leash) { return leash.Owner.IsSet(); })
        || std::ranges::any_of(bursts.Slots, [](const MotionBurst& burst) { return burst.Owner.IsSet(); });
}

void StepHeldMotion(World& world, EntityId entity, MotionAxisOverride& overrides, float dt, Vec3d up)
{
    if (MotionBursts* bursts = world.TryGet<MotionBursts>(entity))
        StepBursts(world, *bursts, overrides, dt, up);
    if (TetherSession* tether = world.TryGet<TetherSession>(entity))
        StepTethers(world, entity, *tether, overrides, dt, up);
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
    StepImpl(ctx.Entities, &ctx.Partitions, static_cast<float>(ctx.Time.DeltaSeconds));
}

void HeldMotionSystem::Step(World& world, float dt)
{
    StepImpl(world, nullptr, dt);
}

void HeldMotionSystem::StepImpl(World& world, const StoragePartitionSet* partitions, float dt)
{
    if (LastWorld != &world)
    {
        Characters.reset();
        LastWorld = &world;
    }
    if (!Characters)
        Characters.emplace(world);
    // Read first, so the many characters holding nothing mark no column changed.
    Held.clear();
    const auto visit = [&](auto& view) {
        const auto bursts = view.template Read<MotionBursts>();
        const auto tethers = view.template Read<TetherSession>();
        const auto modes = view.template Read<LocomotionModeLease>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            if (HoldsMotion(bursts[row], tethers[row]) || modes[row].Owner.IsSet())
                Held.push_back(view.Entity(row));
    };
    if (partitions != nullptr)
        Characters->ForEachChunkIn(*partitions, visit);
    else
        Characters->ForEachChunk(visit);
    const LocomotionModeRegistry* modes = world.TryGetResource<LocomotionModeRegistry>();
    for (const EntityId character : Held)
    {
        if (LocomotionModeLease* lease = world.TryGet<LocomotionModeLease>(character);
            lease != nullptr && lease->Owner.IsSet() && !world.IsAlive(lease->Owner.Entity))
        {
            if (modes != nullptr)
                (void)RequestLocomotionMode(world, character, modes->FreeMode(), ModeRequestClass::Explicit);
            *lease = {};
        }
        MotionAxisOverride* overrides = world.TryGet<MotionAxisOverride>(character);
        const LocomotionOutput* locomotion = static_cast<const World&>(world).TryGet<LocomotionOutput>(character);
        if (overrides == nullptr)
            continue;
        const Vec3d answered = locomotion != nullptr ? locomotion->UpAxis : Vec3d::Zero();
        StepHeldMotion(world, character, *overrides, dt, UnitUpOr(answered, GravityOf(world, character).Up));
    }
}
