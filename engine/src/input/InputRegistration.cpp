#include <input/InputRegistration.h>

#include <app/EngineSchedule.h>
#include <ecs/World.h>
#include <input/InputActionResolveSystem.h>
#include <input/InputActionState.h>
#include <input/InputContextSet.h>

void RegisterInputMapping(World& world, DataAssetCache& dataAssets, InputProfileHandle profile)
{
    InputProfileBinding& binding = world.EnsureResource<InputProfileBinding>();
    binding.Profile = profile;

    world.EnsureResource<InputBindingCache>(dataAssets);
    world.EnsureResource<InputActionState>();
    world.EnsureResource<InputContextSet>();
}

void RegisterInputSystems(EngineSchedule& schedule,
                          DataAssetCache& dataAssets,
                          LoggingProvider& logging,
                          FrameDiscontinuityBus* discontinuities)
{
    schedule.Register<InputActionResolveSystem>(dataAssets, logging, discontinuities);
}
