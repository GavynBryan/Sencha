#include <projectile/ProjectileSystem.h>

#include <ecs/World.h>
#include <math/Angle.h>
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
                                                                  const Vec3d& start, const Quatf& facing,
                                                                  const Vec3d& direction, float length)
{
    const Projectile& authored = flight.Definition.Definition;
    const Vec3d up = facing.RotateVector(Vec3d::Up());
    const Vec3d source = start - direction * state.Spread;
    Flown flown{ .Position = start + direction * length, .Direction = direction, .EndNormal = -direction };
    FrontStop last{ .Position = flown.Position, .Normal = flown.EndNormal };

    const auto fly = [&](std::uint32_t ray) {
        const std::uint32_t bit = 1u << ray;
        if ((state.OpenRays & bit) == 0 || state.HitCount >= authored.MaxHits)
            return;
        const float right = -ToRadians(authored.FrontHalfAngle * AcrossFront(ray));
        const Vec3d heading = Quatf::FromAxisAngle(up, right).RotateVector(direction);
        const Ray3d along(source + heading * state.Spread, heading);
        if (!FlyRay(flight, state, along, length, ray == kMiddleRay ? &flown : nullptr, last))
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
    if (!flown.Crossed)
        state.Spread += length;
    if (state.OpenRays != 0 && state.HitCount < authored.MaxHits)
        return flown;

    flown.Ended = true;
    flown.Position = last.Position;
    flown.EndNormal = last.Normal;
    flown.Stop = last.Kind;
    Splash(state, flight.Definition, flight.Instigator, flown.Position, flown.EndNormal, flight.Now);
    return flown;
}

bool ProjectileSystem::FlyRay(const Flight& flight, ProjectileMotion& state, const Ray3d& along, float length,
                              Flown* path, FrontStop& last)
{
    const Projectile& authored = flight.Definition.Definition;
    // What another ray struck still stands in this one's way, unless the front passes through it.
    std::array<EntityId, kProjectileMaxHits> behind{};
    std::size_t behindCount = 0;
    for (const EntityId struck : StruckBy(state))
        if (Carries(struck, authored.PassesThrough))
            behind[behindCount++] = struck;
    std::array<EntityId, kMostPassedPerTick> ignored{};
    std::size_t ignoredCount = 0;
    std::span<const ResolvedLink> links = ActiveLinksOf(*Entities);
    float flown = 0.0f;

    while (flown < length)
    {
        const Swept swept = Sweep(std::span(behind.data(), behindCount), flight.Definition, flight.Instigator,
                                  along.PointAt(flown), along.Direction, length - flown,
                                  std::span(ignored.data(), ignoredCount), links, nullptr);
        BeyondReachCount += swept.BeyondReach ? 1u : 0u;
        if (swept.Through)
        {
            if (path == nullptr)
                return false;
            if (!CrossLink(flight.Projectile, state, *swept.Through, (flown + swept.Through->Distance) / length))
            {
                links = {};
                continue;
            }
            // It spreads again from the opening, from where the next tick flies on.
            state.Spread = 0.0f;
            state.OpenRays = kWholeProjectileFront;
            path->Position = swept.Through->Exit;
            path->Direction = swept.Through->ExitDirection;
            path->Crossed = swept.Through;
            return true;
        }
        if (!swept.Met)
            return true;

        const Contact& contact = *swept.Met;
        flown += contact.Distance;
        if (Carries(contact.Entity, authored.Ignores))
        {
            if (ignoredCount == ignored.size())
                return true;
            ignored[ignoredCount++] = contact.Entity;
            continue;
        }
        last.Position = along.PointAt(flown);
        if (!MeetWithRay(flight, state, contact, last))
            return false;
        behind[behindCount++] = contact.Entity;
    }
    return true;
}

bool ProjectileSystem::MeetWithRay(const Flight& flight, ProjectileMotion& state, const Contact& contact,
                                   FrontStop& last)
{
    const Projectile& authored = flight.Definition.Definition;
    const bool passes = Carries(contact.Entity, authored.PassesThrough);
    const bool ofTheLevel = contact.Level && !contact.Entity.IsValid();
    // The level is met by many rays in one tick, and shown it once.
    if (!HasStruck(state, contact.Entity) && !(ofTheLevel && last.LevelShown))
        (void)Strike(flight.Projectile, state, flight.Definition, flight.Instigator, contact, flight.Now);
    last.Normal = contact.Normal;
    last.Kind = contact.Level ? ProjectileStopKind::Level : ProjectileStopKind::Struck;
    last.LevelShown = last.LevelShown || ofTheLevel;
    return passes && state.HitCount < authored.MaxHits
        && Entities->IsAlive(flight.Projectile);
}
