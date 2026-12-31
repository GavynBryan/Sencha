#include <strike/StrikeVerbs.h>

#include <abilities/AbilityCueLog.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <controller/Aim.h>
#include <ecs/World.h>
#include <effects/EffectRegistry.h>
#include <math/IsFinite.h>
#include <math/geometry/3d/ConeScatter.h>
#include <physics/PhysicsQueries.h>
#include <strike/ShotSeeds.h>
#include <strike/StrikeArea.h>
#include <time/SimClock.h>
#include <world/GravityFrame.h>
#include <zone/OwnedRay.h>

#include <algorithm>
#include <array>

namespace
{
// The cue families a strike's cues are drawn from (AppendSourcedCue).
constexpr std::uint16_t kTraceCues = 0x5354;
constexpr std::uint16_t kAreaCues = 0x5341;

struct ShownAt
{
    Vec3d Point;
    Vec3d Normal;
    ::GravityFrame GravityFrame;
    EntityId Target;
};

void ShowCue(World& world, EntityId instigator, std::uint16_t family, std::optional<GameplayTagId> cue,
             std::uint64_t tick, const ShownAt& at)
{
    AppendSourcedCue(world, instigator, family, instigator, at.GravityFrame,
                     AbilityCueEntry{ .Cue = cue.value_or(GameplayTagId{}),
                                      .Tick = tick,
                                      .Point = at.Point,
                                      .Normal = at.Normal,
                                      .Target = at.Target });
}

Vec3d EndPointOf(const OwnedRaycastHit& traced)
{
    return traced.Ray.Hit.Hit ? traced.Ray.Hit.Point : traced.Last().End();
}

// In the instigator's own space, where `origin` and `direction` are given. A ray that went through an opening and came
// back is on their straight line again.
Vec3d EndSeenByInstigator(const OwnedRaycastHit& traced, const Vec3d& origin, const Vec3d& direction)
{
    const std::optional<LinkPassage>& through = traced.Ray.Through;
    return through ? origin + direction * through->Distance : EndPointOf(traced);
}
} // namespace

StrikeOperations::StrikeOperations(World& world, const FixedSimulationLoop& clock, const Services& services)
    : Entities(&world)
    , Clock(&clock)
    , Host(services)
    , Delivery(services.Events, services.Queries)
{
    Reach.reserve(kMostAreaStrikes);
}

EffectId StrikeOperations::EffectOf(AuthoredDataRef effect) const
{
    const EffectRegistry* effects = Entities->TryGetResource<EffectRegistry>();
    const EffectId id = effects != nullptr ? effects->Find(effect.Reference->Path) : EffectId{};
    return effects != nullptr && effects->Get(id) != nullptr ? id : EffectId{};
}

AuthoredQueryHandle StrikeOperations::ScaleQuery(std::string_view name)
{
    if (name.empty() || Host.Queries == nullptr)
        return {};
    if (name != ScaleQueryName || !Host.Queries->Registry().IsCurrent(ScaleQueryHandle))
    {
        ScaleQueryHandle = Host.Queries->Registry().Resolve(name);
        ScaleQueryName = name;
    }
    return ScaleQueryHandle;
}

void StrikeOperations::StrikeAlong(EntityId instigator, EffectId effect, AuthoredQueryHandle scaleQuery,
                                   GameplayTagId kind, const OwnedRaycastHit& traced, const FixedSimTime& now)
{
    World& world = *Entities;
    const RaycastHit& hit = traced.Ray.Hit;
    const OwnedRayStretch& last = traced.Last();
    const EntityId target = hit.Entity;
    const GameplayTagId region = Delivery.Region(world, { .Target = target,
                                                          .Region = hit.Region,
                                                          .From = last.From,
                                                          .Direction = last.Direction,
                                                          .Distance = last.Length });
    const float scale = Delivery.Scale(scaleQuery, target, region, kind);
    const std::array<StrikeEffect, 1> effects{ StrikeEffect{ .Effect = effect, .Scale = scale } };
    const ::Strike strike{ .Target = target,
                           .Hit = ProjectileHit{ .Instigator = instigator,
                                                 .Kind = kind,
                                                 .Point = hit.Point,
                                                 .Normal = hit.Normal,
                                                 .Region = region,
                                                 .SurfaceKind = hit.SurfaceKind },
                           .Direction = last.Direction };
    Delivery.Deliver(world, strike, effects, now);
    ++StruckCount;
}

VerbAnswer StrikeOperations::Trace(const VerbInvocation& invocation, EntityId instigator, AuthoredDataRef effect,
                                   float range, float spread, std::optional<GameplayTagId> kind,
                                   std::optional<GameplayTagId> cue, std::optional<GameplayTagId> impactCue,
                                   std::optional<std::string_view> hitScaleQuery, std::optional<Vec3d> heading)
{
    const std::string_view scaleName = hitScaleQuery.value_or("");
    const AuthoredQueryHandle scaleQuery = ScaleQuery(scaleName);
    if (!scaleName.empty() && !scaleQuery.IsValid())
        return VerbArgumentAnswer(VerbAdmission::InvalidArguments, 7);
    const EffectId applied = EffectOf(effect);
    if (!applied.IsValid())
        return VerbArgumentAnswer(VerbAdmission::InvalidArguments, 1);
    World& world = *Entities;
    if (Host.Physics == nullptr || !world.IsAlive(instigator))
        return VerbAdmission::Refused;
    if (heading && (!IsFinite(*heading) || heading->SqrMagnitude() == 0.0f))
        return VerbArgumentAnswer(VerbAdmission::InvalidArguments, 8);

    const Aim aim = AimOf(world, instigator);
    const Vec3d direction = ScatterInCone(heading ? heading->Normalized() : aim.Direction, spread,
                                          NextShotSeed(world, instigator, invocation.Tick));
    const std::array<EntityId, 1> ignored{ instigator };
    const PhysicsQueryFilter filter{ .IncludeTriggers = false, .IgnoreEntities = ignored, .Collision = kShotQuery };
    const OwnedRaycastHit traced = RaycastFromOwner(world, instigator, PhysicsQueries(*Host.Physics),
                                                    Host.LocalCollision, aim.Origin, direction, range, filter);
    const RaycastHit& hit = traced.Ray.Hit;
    ++TraceCount;
    if (hit.Hit)
    {
        if (world.IsAlive(hit.Entity))
            StrikeAlong(instigator, applied, scaleQuery, kind.value_or(GameplayTagId{}), traced,
                        Clock->TimeOfTick(invocation.Tick));
        ShowCue(world, instigator, kTraceCues, impactCue, invocation.Tick,
                { hit.Point, hit.Normal, traced.Last().GravityFrame, hit.Entity });
    }
    ShowCue(world, instigator, kTraceCues, cue, invocation.Tick,
            { EndSeenByInstigator(traced, aim.Origin, direction), direction, GravityFrameOfRoot(world, instigator),
              EntityId{} });
    return VerbAnswer{};
}

VerbAdmission StrikeOperations::Area(const VerbInvocation& invocation, EntityId instigator, Vec3d point, float radius,
                                     AuthoredDataRef effect, std::optional<Vec3d> normal, float scale,
                                     bool needsSight, bool strikesInstigator, std::optional<GameplayTagId> cue)
{
    const EffectId applied = EffectOf(effect);
    if (!applied.IsValid())
        return VerbAdmission::InvalidArguments;
    World& world = *Entities;
    if (Host.Physics == nullptr)
        return VerbAdmission::Refused;
    const Vec3d up = normal.value_or(Vec3d::Up());
    ++AreaCount;
    // Shown whatever it reaches, or whether anything can be struck at all.
    ShowCue(world, instigator, kAreaCues, cue, invocation.Tick,
            { point, up, GravityFrameOfRoot(world, instigator), EntityId{} });
    FindStruckInArea(*Host.Physics, world,
                     StrikeArea{ .Point = point,
                                 .Normal = up,
                                 .Radius = radius,
                                 .Instigator = instigator,
                                 .StrikesInstigator = strikesInstigator,
                                 .NeedsSight = needsSight },
                     Reach);
    // Only what it can change takes one of its places, so props never use them up.
    std::erase_if(Reach, [&](EntityId target) { return !TakesStrikeEffects(world, target); });
    if (Reach.size() > kMostAreaStrikes)
    {
        BeyondMostCount += Reach.size() - kMostAreaStrikes;
        Reach.resize(kMostAreaStrikes);
    }
    const FixedSimTime now = Clock->TimeOfTick(invocation.Tick);
    // From the centre, so whatever it reaches is pushed outward.
    const EffectSource source{ .Instigator = instigator, .Point = point, .HasPoint = true };
    for (const EntityId target : Reach)
        ReachedCount += ApplyStrikeEffect(world, target, applied, now, scale, source) ? 1u : 0u;
    return VerbAdmission::Accepted;
}
