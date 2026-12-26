#include <attach/AttachedLight.h>

#include <attach/AttachmentComponents.h>
#include <ecs/World.h>
#include <presentation/HeldEffects.h>

#include <algorithm>
#include <cmath>
#include <ranges>

float AttachedLightState::Held::IntensityAt(double elapsed) const
{
    const double pulse = PulseSeconds > 0.0f ? (PeakScale - 1.0) * std::exp(-elapsed / PulseSeconds) : 0.0;
    const double held = SteadyIntensity * (1.0 + pulse);
    return static_cast<float>(std::lerp(FromIntensity, held, Timing.Risen(elapsed)) * Timing.Remaining(elapsed));
}

AttachedLightState::Held* AttachedLightState::FindToTakeUp(const World& world, EntityId wornOn, const LeaseOwner& holder)
{
    const auto newestFirst = std::views::reverse(Lights);
    auto found = std::ranges::find_if(
        newestFirst, [&](const Held& light) { return light.Timing.Holder.IsSet() && light.Timing.Holder == holder; });
    if (found == newestFirst.end())
        found = std::ranges::find_if(newestFirst, [&](const Held& light) {
            return light.LastHolder == holder && world.TryGet<Attachment>(light.Entity)->Mount == wornOn;
        });
    return found != newestFirst.end() ? &*found : nullptr;
}

AttachResult AttachedLightState::Hold(World& world, AttachedLightSpec spec, std::uint64_t tick, double tickSeconds,
                                      const LeaseOwner& holder)
{
    if (Settings.ReducedFlashing)
    {
        spec.PeakScale = 1.0f;
        spec.Envelope = WithoutSuddenRamps(spec.Envelope);
    }
    const float steady = spec.Attachment.Light.Intensity;
    spec.Attachment.Light.Intensity = 0.0f;

    std::erase_if(Lights, [&](const Held& light) { return !IsAttached(world, light.Entity); });
    if (Held* const held = FindToTakeUp(world, spec.Attachment.Root, holder))
    {
        const LightAttachmentSpec& at = spec.Attachment;
        const AttachResult moved = MoveAttachment(world, held->Entity, at.Root, at.Root, at.Socket, at.Placement);
        if (moved != AttachResult::Updated)
            return moved;
        PointLightComponent* light = world.TryGet<PointLightComponent>(held->Entity);
        light->Color = spec.Attachment.Light.Color;
        light->Range = spec.Attachment.Light.Range;
        light->PacksFirst = spec.Attachment.Light.PacksFirst;
        if (held->Timing.Holder.IsSet())
            held->Timing.Envelope = spec.Envelope;
        else
        {
            held->FromIntensity = held->IntensityAt(held->Timing.Elapsed(PresentationClock::JustAfter(tick, tickSeconds)));
            held->Timing = EffectTiming::Held(spec.Envelope, tick, holder);
        }
        held->SteadyIntensity = steady;
        held->PeakScale = spec.PeakScale;
        held->PulseSeconds = spec.PulseSeconds;
        return AttachResult::Updated;
    }

    AttachResult result = AttachResult::NoRoot;
    const EntityId entity = CreateLightAttachment(world, spec.Attachment, &result);
    if (entity.IsValid())
        Lights.push_back({ .Entity = entity,
                           .LastHolder = holder,
                           .Timing = EffectTiming::Held(spec.Envelope, tick, holder),
                           .SteadyIntensity = steady,
                           .PeakScale = spec.PeakScale,
                           .PulseSeconds = spec.PulseSeconds });
    return result;
}

void AttachedLightState::Release(const LeaseOwner& holder, std::uint64_t tick, double tickSeconds)
{
    ReleaseHeldEffects(Lights, holder, tick, tickSeconds);
}

void AttachedLightState::Update(World& world, const PresentationClock& now)
{
    std::erase_if(Lights, [&](const Held& light) {
        PointLightComponent* shown = world.IsAlive(light.Entity) ? world.TryGet<PointLightComponent>(light.Entity) : nullptr;
        if (shown == nullptr)
            return true;
        const double elapsed = light.Timing.Elapsed(now);
        if (light.Timing.Expired(elapsed))
        {
            DestroyAttachment(world, light.Entity);
            return true;
        }
        shown->Intensity = light.IntensityAt(elapsed);
        return false;
    });
}
