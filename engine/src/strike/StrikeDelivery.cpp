#include <strike/StrikeDelivery.h>

#include <attributes/AttributeSet.h>
#include <authored/AuthoredEventDispatcher.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <ecs/World.h>
#include <effects/EffectSystem.h>

#include <cmath>

bool TakesStrikeEffects(const World& world, EntityId target)
{
    return world.IsAlive(target) && world.HasComponent<AttributeSet>(target);
}

bool ApplyStrikeEffect(World& world, EntityId target, EffectId effect, const FixedSimTime& now, float scale,
                       const EffectSource& source)
{
    if (!effect.IsValid() || !TakesStrikeEffects(world, target))
        return false;
    (void)ApplyEffect(world, target, effect, now, LeaseOwner{}, scale, source);
    return true;
}

void StrikeDelivery::Deliver(World& world, const Strike& strike, std::span<const StrikeEffect> effects,
                             const FixedSimTime& now)
{
    const EntityId target = strike.Target;
    if (!world.IsAlive(target) || target == strike.Hit.Instigator)
        return;
    const EffectSource source{ .Instigator = strike.Hit.Instigator,
                               .Point = strike.Hit.Point,
                               .Direction = strike.Direction,
                               .HasPoint = true,
                               .HasDirection = strike.Direction.SqrMagnitude() > 0.0f };
    for (const StrikeEffect& applied : effects)
        (void)ApplyStrikeEffect(world, target, applied.Effect, now, applied.Scale, source);
    if (Events != nullptr)
        (void)Events->Announce(target, strike.Hit);
}

float StrikeDelivery::Scale(AuthoredQueryHandle query, EntityId target, GameplayTagId region, GameplayTagId kind)
{
    if (!query.IsValid() || Queries == nullptr)
        return 1.0f;
    ScaleArguments.Resize(3);
    ScaleArguments.Set(0, AuthoredValue::Entity(target));
    ScaleArguments.Set(1, AuthoredValue::Tag(region));
    ScaleArguments.Set(2, AuthoredValue::Tag(kind));
    double scale = 1.0;
    if (Queries->Evaluate(query, ScaleArguments.Values(), ScaleAnswer) != AuthoredQueryStatus::Value
        || !ScaleAnswer.TryGetFloat(scale) || !std::isfinite(scale) || scale < 0.0)
        return 1.0f;
    return static_cast<float>(scale);
}

GameplayTagId StrikeDelivery::Region(const World& world, EntityId target, GameplayTagId struck, const Vec3d& from,
                                     const Vec3d& direction, float distance)
{
    if (struck.IsValid())
        return struck;
    // Past the surface by a body's depth, so a part behind the one met first is still crossed.
    constexpr float kRegionDepth = 2.0f;
    const std::optional<HitRegionHit> region = Regions.Resolve(world, target, from, direction, distance + kRegionDepth);
    return region ? region->Region : GameplayTagId{};
}
