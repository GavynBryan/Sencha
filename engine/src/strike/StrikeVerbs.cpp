#include <strike/StrikeVerbs.h>

#include <abilities/AbilityCueLog.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <controller/Aim.h>
#include <ecs/World.h>
#include <effects/EffectRegistry.h>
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
} // namespace

StrikeOperations::StrikeOperations(World& world, const FixedSimulationLoop& clock, const Services& services)
    : Entities(&world)
    , Clock(&clock)
    , Host(services)
    , Delivery(services.Events, services.Queries)
{
    Reach.reserve(kMostAreaStrikes);
}

StrikeOperations::TraceEnd StrikeOperations::EndOf(const OwnedRaycastHit& owned, const Vec3d& origin,
                                                   const Vec3d& direction, float range)
{
    const LinkedRaycastHit& traced = owned.Ray;
    TraceEnd end{
        .Hit = traced.Hit, .LegFrom = origin, .LegDirection = direction, .GravityFrame = owned.GravityFrame
    };
    float travelled = 0.0f;
    if (traced.Through)
    {
        end.LegFrom = traced.Through->Exit;
        end.LegDirection = traced.Through->ExitDirection;
        travelled = traced.Through->Distance;
    }
    end.LegDistance = (traced.Hit.Hit ? traced.Hit.Distance : range) - travelled;
    end.Point = traced.Hit.Hit ? traced.Hit.Point : end.LegFrom + end.LegDirection * end.LegDistance;
    end.Leaves = traced.Through ? origin + direction * travelled : end.Point;
    return end;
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
                                   GameplayTagId kind, const TraceEnd& end, const FixedSimTime& now)
{
    World& world = *Entities;
    const EntityId target = end.Hit.Entity;
    const GameplayTagId region = Delivery.Region(world, { .Target = target,
                                                          .Region = end.Hit.Region,
                                                          .From = end.LegFrom,
                                                          .Direction = end.LegDirection,
                                                          .Distance = end.LegDistance });
    const float scale = Delivery.Scale(scaleQuery, target, region, kind);
    const std::array<StrikeEffect, 1> effects{ StrikeEffect{ .Effect = effect, .Scale = scale } };
    const ::Strike strike{ .Target = target,
                           .Hit = ProjectileHit{ .Instigator = instigator,
                                                 .Kind = kind,
                                                 .Point = end.Point,
                                                 .Normal = end.Hit.Normal,
                                                 .Region = region,
                                                 .SurfaceKind = end.Hit.SurfaceKind },
                           .Direction = end.LegDirection };
    Delivery.Deliver(world, strike, effects, now);
    ++StruckCount;
}

VerbAnswer StrikeOperations::Trace(const VerbInvocation& invocation, EntityId instigator, AuthoredDataRef effect,
                                   float range, float spread, std::optional<GameplayTagId> kind,
                                   std::optional<GameplayTagId> cue, std::optional<GameplayTagId> impactCue,
                                   std::optional<std::string_view> hitScaleQuery)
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

    const Aim aim = AimOf(world, instigator);
    const Vec3d direction = ScatterInCone(aim.Direction, spread, NextShotSeed(world, instigator, invocation.Tick));
    const std::array<EntityId, 1> ignored{ instigator };
    const PhysicsQueryFilter filter{ .IncludeTriggers = false, .IgnoreEntities = ignored, .Collision = kShotQuery };
    const TraceEnd end = EndOf(RaycastFromOwner(world, instigator, PhysicsQueries(*Host.Physics), Host.LocalCollision,
                                                aim.Origin, direction, range, filter),
                               aim.Origin, direction, range);
    ++TraceCount;
    if (end.Hit.Hit)
    {
        if (world.IsAlive(end.Hit.Entity))
            StrikeAlong(instigator, applied, scaleQuery, kind.value_or(GameplayTagId{}), end,
                        Clock->TimeOfTick(invocation.Tick));
        AppendSourcedCue(world, instigator, kTraceCues, instigator, end.GravityFrame,
                         AbilityCueEntry{ .Cue = impactCue.value_or(GameplayTagId{}),
                                          .Tick = invocation.Tick,
                                          .Point = end.Point,
                                          .Normal = end.Hit.Normal,
                                          .Target = end.Hit.Entity });
    }
    AppendSourcedCue(world, instigator, kTraceCues, instigator, GravityFrameOfRoot(world, instigator),
                     AbilityCueEntry{ .Cue = cue.value_or(GameplayTagId{}),
                                      .Tick = invocation.Tick,
                                      .Point = end.Leaves,
                                      .Normal = direction,
                                      .Target = EntityId{} });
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
    AppendSourcedCue(world, instigator, kAreaCues, instigator, GravityFrameOfRoot(world, instigator),
                     AbilityCueEntry{ .Cue = cue.value_or(GameplayTagId{}),
                                      .Tick = invocation.Tick,
                                      .Point = point,
                                      .Normal = up,
                                      .Target = EntityId{} });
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
