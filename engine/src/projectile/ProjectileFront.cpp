#include <projectile/ProjectileSystem.h>

#include <ecs/World.h>
#include <math/Angle.h>
#include <world/transform/TransformComponents.h>
#include <zone/ResolvedLinks.h>

#include <array>
#include <span>

namespace
{
constexpr std::uint32_t kMiddleRay = kProjectileFrontRays / 2;

// From -1 at the front's left edge to 1 at its right.
float AcrossFront(std::uint32_t ray)
{
    return (static_cast<float>(ray) - kMiddleRay) / kMiddleRay;
}
} // namespace

std::optional<ProjectileSystem::Flown> ProjectileSystem::FlyFront(const Flight& flight, ProjectileMotion& state,
                                                                  const Vec3d& start, const Vec3d& direction,
                                                                  float length)
{
    const Vec3d up = std::as_const(*Entities).TryGet<LocalTransform>(flight.Projectile)->Value.Rotation.RotateVector(Vec3d::Up());
    const Projectile& authored = flight.Definition.Definition;
    const Vec3d source = start - direction * state.Spread;
    Flown flown{ .Position = start + direction * length, .Direction = direction, .EndNormal = -direction };

    const auto fly = [&](std::uint32_t ray) {
        const std::uint32_t bit = 1u << ray;
        if ((state.OpenRays & bit) == 0 || state.HitCount >= authored.MaxHits)
            return;
        const float right = -ToRadians(authored.FrontHalfAngle * AcrossFront(ray));
        const Vec3d heading = Quatf::FromAxisAngle(up, right).RotateVector(direction);
        if (!FlyRay(flight, state, source + heading * state.Spread, heading, length, ray == kMiddleRay, flown))
            state.OpenRays &= ~bit;
    };
    for (std::uint32_t ray = 0; ray < kProjectileFrontRays; ++ray)
    {
        if (ray != kMiddleRay)
            fly(ray);
        if (!Entities->IsAlive(flight.Projectile))
            return std::nullopt;
    }
    // Last, since it may take the front through a link, away from what the others meet on this side.
    fly(kMiddleRay);
    if (!Entities->IsAlive(flight.Projectile))
        return std::nullopt;
    if (flown.Crossed)
        return flown;

    state.Spread += length;
    if (state.OpenRays == 0 || state.HitCount >= authored.MaxHits)
    {
        flown.Ended = true;
        Splash(state, flight.Definition, flight.Instigator, flown.Position, flown.EndNormal, flight.Now);
    }
    return flown;
}

bool ProjectileSystem::FlyRay(const Flight& flight, ProjectileMotion& state, const Vec3d& from,
                              const Vec3d& direction, float length, bool isPath, Flown& flown)
{
    const Projectile& authored = flight.Definition.Definition;
    // What another ray struck still stands in this one's way, unless the front passes through it.
    std::array<EntityId, kProjectileMaxHits> passed{};
    std::size_t count = 0;
    for (const EntityId struck : StruckBy(state))
        if (Carries(struck, authored.PassesThrough))
            passed[count++] = struck;

    while (true)
    {
        const Swept swept = Sweep(std::span(passed.data(), count), flight.Definition, flight.Instigator, from, direction,
                                  length, {}, ActiveLinksOf(*Entities), nullptr);
        BeyondReachCount += swept.BeyondReach ? 1u : 0u;
        if (swept.Through)
        {
            // It spreads again from an opening, as a ripple does. The rays beside its path stop there.
            if (!isPath || !CrossLink(flight.Projectile, state, *swept.Through, swept.Through->Distance / length))
                return false;
            state.Spread = 0.0f;
            state.OpenRays = kWholeProjectileFront;
            flown.Position = swept.Through->Exit;
            flown.Direction = swept.Through->ExitDirection;
            flown.Crossed = swept.Through;
            return true;
        }
        if (!swept.Met)
            return true;

        const Contact& contact = *swept.Met;
        const bool ignored = Carries(contact.Entity, authored.Ignores);
        const bool passes = ignored || Carries(contact.Entity, authored.PassesThrough);
        if (!ignored && !HasStruck(state, contact.Entity))
        {
            const bool levelAlreadyShown = flown.Stop == ProjectileStopKind::Level && !contact.Entity.IsValid();
            flown.Stop = contact.Level ? ProjectileStopKind::Level : ProjectileStopKind::Struck;
            flown.EndNormal = contact.Normal;
            // The level is met by many rays in one tick, and shown it once.
            if (!levelAlreadyShown)
                (void)Strike(flight.Projectile, state, flight.Definition, flight.Instigator, contact, flight.Now);
        }
        if (!passes || count == passed.size() || !Entities->IsAlive(flight.Projectile))
            return false;
        passed[count++] = contact.Entity;
    }
}
