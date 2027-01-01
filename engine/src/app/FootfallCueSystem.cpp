#include <app/FootfallCueSystem.h>

#include <abilities/CuePresentationLibrary.h>
#include <abilities/CuePresenter.h>
#include <app/GameContexts.h>
#include <ecs/World.h>

#include <algorithm>

namespace
{
float ShareOf(float speed, float full)
{
    return full > 0.0f ? std::clamp(speed / full, 0.0f, 1.0f) : 1.0f;
}
} // namespace

FootfallCue CueOf(const Footfalls& authored, const Footfall& footfall)
{
    if (footfall.Cause == FootfallCause::Step)
        return { authored.StepCue, ShareOf(footfall.Speed, authored.FullStepSpeed) };
    if (footfall.Cause == FootfallCause::Jump)
        return { authored.JumpCue, 1.0f };
    const bool hard = authored.HardLandCue.IsValid() && footfall.Speed >= authored.HardLandSpeed;
    return { hard ? authored.HardLandCue : authored.LandCue, ShareOf(footfall.Speed, authored.FullLandSpeed) };
}

void FootfallCueSystem::PostFixed(PostFixedContext& ctx)
{
    Present(ctx.Entities, ctx.Time.TickIndex);
}

void FootfallCueSystem::Present(const World& world, std::uint64_t tick)
{
    const FootfallLog* log = world.TryGetResource<FootfallLog>();
    const CuePresentationLibrary* library = world.TryGetResource<CuePresentationLibrary>();
    if (log == nullptr || library == nullptr)
        return;
    CuePresenter cues(world, *library, *Verbs, tick);
    for (const Footfall& footfall : log->Rows)
    {
        const Footfalls* authored = world.TryGet<Footfalls>(footfall.Entity);
        if (authored == nullptr)
            continue;
        const FootfallCue made = CueOf(*authored, footfall);
        cues.Once(made.Cue, { .Actor = footfall.Entity,
                              .Point = footfall.Point,
                              .Normal = footfall.Normal,
                              .Strength = made.Strength,
                              .SurfaceKind = footfall.SurfaceKind });
    }
}
