#include <render/MeshTints.h>

#include <ecs/World.h>
#include <presentation/HeldEffects.h>

#include <algorithm>

namespace
{
double EndsAfter(const EffectTiming& timing, double tickSeconds)
{
    return static_cast<double>(timing.StartTick) * tickSeconds + timing.ReleaseAt + timing.Envelope.Release;
}

// The moment an effect begun by `tick` is zero seconds old.
PresentationClock JustAfter(std::uint64_t tick, double tickSeconds)
{
    return { .Tick = tick + 1, .Alpha = 0.0, .TickSeconds = tickSeconds };
}
} // namespace

MeshTint MeshTints::HeldTint::ShownAt(double elapsed) const
{
    return ScaledTint(TintBetween(From, To, Timing.Risen(elapsed)), Timing.Remaining(elapsed));
}

void MeshTints::Flash(MeshTintSpec spec, std::uint64_t tick, double tickSeconds)
{
    if (ReducedFlashing)
    {
        spec.Envelope = WithoutSuddenRamps(spec.Envelope);
        spec.Tint.Glow = Vec3d::Zero();
    }
    StartHeldEffect(Flashes, kMaxFlashes,
                    FlashTint{ .Entity = spec.Entity, .Timing = EffectTiming::Once(spec.Envelope, tick), .Tint = spec.Tint },
                    tickSeconds, [&](const FlashTint& flash) { return EndsAfter(flash.Timing, tickSeconds); });
}

void MeshTints::Hold(MeshTintSpec spec, std::uint64_t tick, double tickSeconds, const LeaseOwner& holder)
{
    if (ReducedFlashing)
        spec.Envelope = WithoutSuddenRamps(spec.Envelope);
    Release(holder, tick, tickSeconds);
    auto held = std::ranges::find_if(HeldTints, [&](const HeldTint& before) {
        return before.Taker == holder && before.Entity == spec.Entity;
    });
    if (held == HeldTints.end())
        held = HeldTints.insert(held, { .Entity = spec.Entity, .Taker = holder });
    else
        held->From = held->ShownAt(held->Timing.Elapsed(JustAfter(tick, tickSeconds)));
    held->To = spec.Tint;
    held->Timing = EffectTiming::Held(spec.Envelope, tick, holder);
}

void MeshTints::Release(const LeaseOwner& holder, std::uint64_t tick, double tickSeconds)
{
    ReleaseHeldEffects(HeldTints, holder, tick, tickSeconds);
}

void MeshTints::LayOver(EntityId entity, const MeshTint& tint)
{
    MeshTint& shown = Shown[entity];
    shown = TintOver(tint, shown);
}

void MeshTints::Update(const World& world, const PresentationClock& now)
{
    for (auto& [entity, tint] : Shown)
        tint = {};
    const auto gone = [&](const auto& tint) { return !world.IsAlive(tint.Entity); };
    std::erase_if(HeldTints, gone);
    std::erase_if(Flashes, gone);
    DropExpiredEffects(HeldTints, now);
    DropExpiredEffects(Flashes, now);
    for (const HeldTint& held : HeldTints)
        LayOver(held.Entity, held.ShownAt(held.Timing.Elapsed(now)));
    for (const FlashTint& flash : Flashes)
        LayOver(flash.Entity, ScaledTint(flash.Tint, flash.Timing.Level(flash.Timing.Elapsed(now))));
    std::erase_if(Shown, [](const auto& shown) { return shown.second == MeshTint{}; });
}

PackedMeshTint MeshTints::On(EntityId entity) const
{
    if (Shown.empty())
        return {};
    const auto shown = Shown.find(entity);
    return shown != Shown.end() ? Packed(shown->second) : PackedMeshTint{};
}

void PresentMeshTints(World& world, const FixedSimulationLoop& clock, double presentationAlpha)
{
    if (MeshTints* tints = world.TryGetResource<MeshTints>())
        tints->Update(world, PresentationClock::At(clock, presentationAlpha));
}
