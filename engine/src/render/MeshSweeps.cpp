#include <render/MeshSweeps.h>

#include <presentation/HeldEffects.h>

#include <cmath>

Vec4 SweepInWorld(const MeshSweep& sweep, const Mat4& worldMatrix)
{
    if (sweep.Amount <= 0.0f)
        return Vec4{};
    const Vec3d from = worldMatrix.TransformPoint(sweep.From);
    return Vec4{ from.X, from.Y, from.Z, sweep.Amount };
}

float MeshSweeps::HeldSweep::AmountAt(double elapsed) const
{
    return std::lerp(FromAmount, To.Amount, static_cast<float>(Timing.Progress(elapsed)));
}

void MeshSweeps::Hold(const MeshSweepSpec& spec, std::uint64_t tick, double tickSeconds, const LeaseOwner& holder)
{
    HeldSweep& held = TakeUpHold(HeldSweeps, spec.Entity, holder, tick, tickSeconds);
    held.FromAmount = held.AmountAt(held.Timing.Elapsed(PresentationClock::JustAfter(tick, tickSeconds)));
    held.To = spec.Sweep;
    held.Timing = EffectTiming::Held({ .Attack = spec.Seconds }, tick, holder);
}

void MeshSweeps::Release(const LeaseOwner& holder, std::uint64_t tick, double tickSeconds)
{
    ReleaseHeldEffects(HeldSweeps, holder, tick, tickSeconds);
}

void MeshSweeps::Update(const World& world, const PresentationClock& now)
{
    // Emptied and not cleared, so that a sweep that stays allocates nothing each frame.
    for (auto& [entity, sweep] : Shown)
        sweep = {};
    DropEffectsOfDeadEntities(HeldSweeps, world);
    DropExpiredEffects(HeldSweeps, now);
    for (const HeldSweep& held : HeldSweeps)
    {
        const float amount = held.AmountAt(held.Timing.Elapsed(now));
        if (amount > 0.0f)
            Shown[held.Entity] = { .From = held.To.From, .Amount = amount };
        else
            Shown.erase(held.Entity);
    }
    std::erase_if(Shown, [](const auto& shown) { return shown.second.Amount <= 0.0f; });
}

MeshSweep MeshSweeps::On(EntityId entity) const
{
    if (Shown.empty())
        return {};
    const auto shown = Shown.find(entity);
    return shown != Shown.end() ? shown->second : MeshSweep{};
}
