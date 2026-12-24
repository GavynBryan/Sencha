#include <spatial/acoustic/AcousticLinkSystem.h>

#include <app/GameContexts.h>
#include <ecs/World.h>
#include <zone/ResolvedLinks.h>

void AcousticLinkSystem::PreSimulate(PreSimulateContext& context)
{
    Update(context.Entities);
}

void AcousticLinkSystem::Update(World& world)
{
    AcousticZones* zones = world.TryGetResource<AcousticZones>();
    if (zones == nullptr)
        return;
    Active.clear();
    for (const ResolvedLink& link : ActiveLinksOf(world))
        Active.push_back({ link.ZoneA, link.ZoneB, link.FrameA, link.FrameB });
    zones->JoinLinks(Active);
}
