#include <projectile/ProjectileVerbs.h>

#include <authored/AuthoredApi.h>
#include <controller/Aim.h>
#include <core/hash/SplitMix64.h>
#include <core/assets/AssetRef.h>
#include <ecs/World.h>
#include <projectile/ProjectileSystem.h>
#include <strike/ShotSeeds.h>

#include <algorithm>
#include <string>
#include <utility>

VerbAdmission ProjectileOperations::Launch(const VerbInvocation& invocation, EntityId instigator,
                                          const AssetRef& projectile, std::optional<Vec3d> origin,
                                          std::optional<Vec3d> direction, float spread, float speedScale,
                                          float magnitude, float splashScale, std::optional<float> across,
                                          float scatterAcross, float scatterUp)
{
    ProjectileLaunch launch{ .Prefab = System->PrefabOf(projectile),
                             .Instigator = instigator,
                             .Tick = invocation.Tick,
                             .SpreadDegrees = spread,
                             .SpeedScale = speedScale,
                             .Magnitude = magnitude,
                             .SplashScale = splashScale };
    if (!launch.Prefab.IsValid())
        return VerbAdmission::UnresolvedReference;

    const World& world = *Entities;
    if ((!origin.has_value() || !direction.has_value()) && world.IsAlive(instigator))
    {
        const Aim aim = AimOf(world, instigator);
        launch.Origin = aim.Origin;
        launch.Direction = aim.Direction;
    }
    if (origin.has_value())
        launch.Origin = *origin;
    if (direction.has_value())
        launch.Direction = *direction;
    launch.Seed = NextShotSeed(*Entities, instigator, invocation.Tick);
    if (across.has_value() || scatterAcross > 0.0f || scatterUp > 0.0f)
    {
        std::uint64_t draws = launch.Seed;
        const float aside = across.value_or(0.0f) + scatterAcross * (2.0f * SplitMix64Unit(draws) - 1.0f);
        const float rise = scatterUp * (2.0f * SplitMix64Unit(draws) - 1.0f);
        launch.Direction = TurnedRightAndUp(world, instigator, launch.Direction,
                                            spread * std::clamp(aside, -1.0f, 1.0f), spread * rise);
        launch.SpreadDegrees = 0.0f;
    }

    ProjectileLaunchResult result = ProjectileLaunchResult::Refused;
    (void)System->Launch(launch, &result);
    return ProjectileLaunchAdmission(result);
}

VerbAdmission ProjectileLaunchAdmission(ProjectileLaunchResult result)
{
    switch (result)
    {
    case ProjectileLaunchResult::Launched: return VerbAdmission::Accepted;
    case ProjectileLaunchResult::Full: return VerbAdmission::QueueFull;
    case ProjectileLaunchResult::Unresolved: return VerbAdmission::UnresolvedReference;
    case ProjectileLaunchResult::Refused: break;
    }
    return VerbAdmission::Refused;
}
