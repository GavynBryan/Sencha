#include <projectile/ProjectileSystem.h>

#include <abilities/AbilityCueLog.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <assets/runtime/AssetSystem.h>
#include <attributes/AttributeSet.h>
#include <authored/AuthoredNameResolver.h>
#include <core/console/ConsoleRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/JsonArchive.h>
#include <ecs/World.h>
#include <effects/EffectSystem.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <logic/ResponsesSystem.h>
#include <math/IsFinite.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/ConeScatter.h>
#include <math/geometry/3d/FacingRotation.h>
#include <net/NetReplicationComponents.h>
#include <net/NetSpawnPrefab.h>
#include <net/NetTickEstimator.h>
#include <net/ReplicationInterpolation.h>
#include <particles/ParticleEmitterComponent.h>
#include <physics/CollisionShape.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterMoverLink.h>
#include <physics/LevelGeometry.h>
#include <physics/components/RigidBody.h>
#include <projectile/ProjectileHit.h>
#include <render/StaticMeshComponent.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <world/GravityFrame.h>
#include <world/SimulationAuthority.h>
#include <world/WorldGravity.h>
#include <world/relocation/Relocation.h>
#include <world/scene/SceneInstance.h>
#include <world/scene/SceneInstanceIndex.h>
#include <world/serialization/ComponentSerializer.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>
#include <zone/CrossingAdmission.h>
#include <zone/KeptWithZone.h>
#include <zone/ResolvedLinks.h>
#include <zone/ZoneMembership.h>
#include <zone/ZonePlacement.h>
#include <zone/ZoneStateMemory.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <utility>

namespace
{
// How far past a contact a projectile that passes through resumes, so the next
// sweep does not begin inside what it just struck.
constexpr float kPassThroughStep = 0.001f;
// How far off a surface a splash looks for sight, so the surface itself does not
// block it.
constexpr float kSightLift = 0.02f;
// Seconds of lifetime too few to fly.
constexpr float kSpentLifetime = 1.0e-5f;
// Ignored entities one tick's path may pass; a path crossing more flies on.
constexpr std::size_t kMostPassedPerTick = 8;

// One link a tick, as for a character: a remainder that reaches another aperture
// stops in front of it and crosses it on the next tick.
float ShortOfAnotherAperture(const World& world, const LinkPassage& through, const Vec3d& from,
                             const Vec3d& direction, float length)
{
    const ResolvedLinks* links = world.TryGetResource<ResolvedLinks>();
    if (links == nullptr)
        return length;
    const std::optional<LinkEndCrossing> next =
        NextApertureAfterExit(*links, through.Id, through.Entered, from, from + direction * length);
    if (!next)
        return length;
    const ApertureFrame& nextFrame = *next->End.Frame;
    const float approach = std::max(-direction.Dot(nextFrame.Normal), 0.0f);
    if (approach == 0.0f)
        return 0.0f;
    // The read-back error is a distance along the normal; the path covers it 1 / approach times over.
    const float readBackAlongPath = ApertureReadBackError(nextFrame) / approach;
    const float stopShortBy = std::max(ApertureTolerance::PlaneSide, readBackAlongPath);
    return std::max(next->Crossing.Fraction * length - stopShortBy, 0.0f);
}

// A position that reads as behind the exit would send the next tick into the wall the exit is set on.
Vec3d KeptInFrontOfExit(const World& world, const std::optional<LinkPassage>& crossed, const Vec3d& position)
{
    const ResolvedLinks* links = crossed ? world.TryGetResource<ResolvedLinks>() : nullptr;
    const ApertureFrame* exit = links != nullptr ? links->FrameOf(crossed->Id, OtherSide(crossed->Entered)) : nullptr;
    if (exit == nullptr || ClassifyApertureSide(*exit, position) != ApertureSide::Back)
        return position;
    return MovedToApertureStandOff(*exit, position);
}

bool Struck(const ProjectileMotion& motion, EntityId entity)
{
    return std::find(motion.Hits.begin(), motion.Hits.begin() + motion.HitCount, entity)
        != motion.Hits.begin() + motion.HitCount;
}
} // namespace

std::string_view ProjectileLaunchResultName(ProjectileLaunchResult result)
{
    switch (result)
    {
    case ProjectileLaunchResult::Launched: return "launched";
    case ProjectileLaunchResult::Refused: return "refused";
    case ProjectileLaunchResult::Full: return "full";
    case ProjectileLaunchResult::Unresolved: return "unresolved";
    }
    return "unknown";
}

std::size_t ProjectilesInFlight(const World& world)
{
    const ProjectileCount* count = world.TryGetResource<ProjectileCount>();
    return count != nullptr ? count->InFlight : 0;
}

std::size_t ProjectileCapacity(const World& world)
{
    const ProjectileCount* count = world.TryGetResource<ProjectileCount>();
    return count != nullptr ? count->Capacity : kProjectileDefaultCapacity;
}

void ComponentTraits<ProjectileMotion>::OnAdd(ProjectileMotion&, World& world, EntityId)
{
    if (ProjectileCount* count = world.TryGetResource<ProjectileCount>())
        ++count->InFlight;
}

void ComponentTraits<ProjectileMotion>::OnRemove(const ProjectileMotion&, World& world, EntityId)
{
    if (ProjectileCount* count = world.TryGetResource<ProjectileCount>(); count != nullptr && count->InFlight > 0)
        --count->InFlight;
}

ProjectileSystem::ProjectileSystem(World& world, const Services& services)
    : Entities(&world)
    , Host(services)
{
    if (world.TryGetResource<ProjectileCount>() == nullptr)
        world.AddResource<ProjectileCount>();
    if (world.TryGetResource<ProjectileDefinitions>() == nullptr)
        world.AddResource<ProjectileDefinitions>();
    if (world.TryGetResource<ProjectileStops>() == nullptr)
        world.AddResource<ProjectileStops>();
    Scratch.reserve(256);
    Overlaps.reserve(64);
    if (Host.Console != nullptr)
        RegisterConsole(*Host.Console);
}

AssetId ProjectileSystem::PrefabOf(std::string_view path) const
{
    if (Host.Assets == nullptr || path.empty())
        return AssetId{};
    const AssetRecord* record = Host.Assets->Resolve(path, AssetType::Scene);
    return record != nullptr ? record->Id : AssetId{};
}

AssetId ProjectileSystem::PrefabOf(const AssetRef& reference) const
{
    return reference.Id.IsValid() ? reference.Id : PrefabOf(reference.Path);
}

std::optional<Projectile> ProjectileSystem::AuthoredOf(AssetId prefab) const
{
    if (Host.Prefabs == nullptr || Host.Logging == nullptr)
        return std::nullopt;
    const std::optional<JsonValue> record =
        Host.Prefabs->RootComponent(prefab, ResolveComponentTypeId<Projectile>());
    if (!record.has_value())
        return std::nullopt;
    SceneSerializationContext context(*Host.Logging);
    JsonReadArchive archive(*record);
    Projectile projectile;
    if (!SceneComponentSerialization::LoadFields(archive, projectile, context, Entities))
        return std::nullopt;
    return projectile;
}

std::uint64_t ProjectileSystem::NextSeed(EntityId instigator, std::uint64_t tick)
{
    if (tick != SeedTick)
    {
        SeedTick = tick;
        SeedsThisTick.clear();
    }
    const std::uint32_t ordinal = SeedsThisTick[instigator]++;
    std::uint64_t seed = (static_cast<std::uint64_t>(instigator.Index) << 32) | instigator.Generation;
    for (const std::uint64_t part : { tick, static_cast<std::uint64_t>(ordinal) })
    {
        seed ^= part + 0x9E3779B97F4A7C15ull + (seed << 6) + (seed >> 2);
        seed = (seed ^ (seed >> 30)) * 0xBF58476D1CE4E5B9ull;
        seed = (seed ^ (seed >> 27)) * 0x94D049BB133111EBull;
        seed ^= seed >> 31;
    }
    return seed;
}

std::optional<std::uint32_t> ProjectileSystem::Resolve(AssetId prefab, EntityId root)
{
    ProjectileDefinitions& definitions = Entities->GetResource<ProjectileDefinitions>();
    if (const auto found = definitions.ByPrefab.find(prefab); found != definitions.ByPrefab.end())
        return found->second;

    const Projectile* authored = std::as_const(*Entities).TryGet<Projectile>(root);
    if (authored == nullptr)
        return std::nullopt;

    ResolvedProjectile resolved{ .Prefab = prefab, .Definition = *authored };
    Projectile& d = resolved.Definition;
    AuthoredNameResolver names(*Entities);
    if (!std::isfinite(d.Speed) || d.Speed <= 0.0f || !std::isfinite(d.Radius) || d.Radius < 0.0f
        || !std::isfinite(d.Lifetime) || d.Lifetime <= 0.0f || !std::isfinite(d.GravityScale)
        || !std::isfinite(d.SplashRadius) || d.SplashRadius < 0.0f)
        names.Fail("its speed and lifetime must be positive, and its radius, gravity and splash finite");
    d.MaxHits = std::clamp<std::uint32_t>(d.MaxHits, 1u, static_cast<std::uint32_t>(kProjectileMaxHits));

    names.Effect(d.HitEffect.View(), resolved.HitEffect);
    names.Effect(d.ScaledEffect.View(), resolved.ScaledEffect);
    names.Effect(d.SplashEffect.View(), resolved.SplashEffect);
    if (!d.HitScaleQuery.Empty() && names.Resolved())
    {
        resolved.HitScale = Host.Queries != nullptr ? Host.Queries->Registry().Resolve(d.HitScaleQuery.View())
                                                    : AuthoredQueryHandle{};
        if (!resolved.HitScale.IsValid())
            names.Fail("no authored query is declared as '" + std::string(d.HitScaleQuery.View()) + "'");
    }

    if (!names.Resolved())
    {
        if (Host.Logging != nullptr)
            Host.Logging->GetLogger<ProjectileSystem>().Error(
                "Projectile prefab {} will not launch: {}", AssetIdToString(prefab), names.Problem());
        return std::nullopt;
    }

    const auto index = static_cast<std::uint32_t>(definitions.Entries.size());
    definitions.Entries.push_back(resolved);
    definitions.ByPrefab.emplace(prefab, index);
    return index;
}

EntityId ProjectileSystem::Launch(const ProjectileLaunch& launch, ProjectileLaunchResult* result)
{
    ProjectileLaunchResult ignored;
    ProjectileLaunchResult& outcome = result != nullptr ? *result : ignored;
    auto refuse = [&](ProjectileLaunchResult why) {
        outcome = why;
        ++RefusalCount;
        return EntityId{};
    };

    World& world = *Entities;
    if (!IsSimulationAuthority(world) || Host.Physics == nullptr || Host.Prefabs == nullptr)
        return refuse(ProjectileLaunchResult::Refused);
    if (!IsFinite(launch.Origin) || !IsFinite(launch.Direction) || launch.Direction.SqrMagnitude() < 1.0e-10f
        || !std::isfinite(launch.SpeedScale) || launch.SpeedScale <= 0.0f || !std::isfinite(launch.Magnitude)
        || !std::isfinite(launch.SplashScale) || launch.SplashScale < 0.0f || !std::isfinite(launch.SpreadDegrees))
        return refuse(ProjectileLaunchResult::Refused);
    if (launch.Instigator.IsValid() && !world.IsAlive(launch.Instigator))
        return refuse(ProjectileLaunchResult::Refused);
    if (ProjectilesInFlight(world) >= GetCapacity())
        return refuse(ProjectileLaunchResult::Full);

    const ProjectileDefinitions& definitions = world.GetResource<ProjectileDefinitions>();
    const auto known = definitions.ByPrefab.find(launch.Prefab);
    if (known == definitions.ByPrefab.end() && Host.Prefabs->Prepare(launch.Prefab) != NetPrefabReadiness::Ready)
        return refuse(ProjectileLaunchResult::Unresolved);

    const StoragePartitionId partition = ZonePartitionOf(world, launch.Instigator, launch.Origin)
                                             .value_or(launch.Instigator.IsValid()
                                                           ? world.GetEntityPartition(launch.Instigator)
                                                           : StoragePartitionId::Default());
    const EntityId root = Host.Prefabs->Instantiate(launch.Prefab, world, partition);
    if (!root.IsValid())
        return refuse(ProjectileLaunchResult::Unresolved);
    const std::optional<std::uint32_t> index = Resolve(launch.Prefab, root);
    if (!index.has_value())
    {
        Host.Prefabs->Despawn(world, root);
        return refuse(ProjectileLaunchResult::Unresolved);
    }
    const ResolvedProjectile& definition = world.GetResource<ProjectileDefinitions>().Entries[*index];
    if (definition.Definition.Kept && KeepsLevelState(world))
        (void)KeepWithZone(world, root);

    InheritGravityFrame(world, root, launch.Instigator);
    const GravityFrame frame = GravityFrameOf(world, root);
    const Vec3d directionInFrame =
        ScatterInCone(WorldToFrame(frame, launch.Direction.Normalized()), launch.SpreadDegrees, launch.Seed);
    const Vec3d direction = FrameToWorld(frame, directionInFrame);
    world.AddComponent<ProjectileFlight>(root, ProjectileFlight{ .Instigator = launch.Instigator,
                                                                 .LaunchTick = launch.Tick != 0 ? launch.Tick
                                                                                                : LastTick + 1,
                                                                 .EndTick = 0,
                                                                 .Shown = true });
    world.AddComponent<ProjectileMotion>(
        root, ProjectileMotion{ .Velocity = direction * (definition.Definition.Speed * launch.SpeedScale),
                                .Remaining = launch.MaxDistance > 0.0f
                                    ? std::min(definition.Definition.Lifetime,
                                               launch.MaxDistance / (definition.Definition.Speed * launch.SpeedScale))
                                    : definition.Definition.Lifetime,
                                .Magnitude = launch.Magnitude,
                                .SplashScale = launch.SplashScale,
                                .Definition = *index });
    PlaceSpawnedRoot(world, root, launch.Origin, FrameToWorld(frame, FacingRotation(directionInFrame)));
    SeedZoneTraversal(world, root, launch.Origin);
    // Every machine draws it: the prefab names its body, and the root alone
    // travels, as for any replicated group.
    if (!world.HasComponent<NetReplicated>(root))
        world.AddComponent<NetReplicated>(root, NetReplicated{});
    NameNetSpawnPrefab(world, root, launch.Prefab);

    ++LaunchCount;
    outcome = ProjectileLaunchResult::Launched;
    return root;
}

void ProjectileSystem::FixedLogic(FixedLogicContext& ctx)
{
    World& world = *Entities;
    LastTick = ctx.Time.TickIndex;
    if (!world.IsRegistered<ProjectileFlight>())
        return;
    if (!IsSimulationAuthority(world))
    {
        Present(ctx);
        return;
    }
    if (Host.Physics == nullptr)
        return;
    world.GetResource<ProjectileStops>().Entries.clear();

    // Gathered first: a strike applies effects and delivers, either of which can
    // make structural changes.
    if (!Flying)
        Flying.emplace(world);
    Scratch.clear();
    Flying->ForEachChunkIn(ctx.Partitions, [&](auto& view) {
        for (std::uint32_t i = 0; i < view.Count(); ++i)
            Scratch.push_back(view.Entity(i));
    });
    const Gravity worldGravity = WorldGravityOf(world);
    for (const EntityId projectile : Scratch)
        if (world.IsAlive(projectile) && world.HasComponent<ProjectileMotion>(projectile))
            Fly(projectile, ctx.Time, worldGravity);

    // Ended projectiles are kept long enough for their end to reach every peer,
    // hidden and inert, then go.
    if (!Flights)
        Flights.emplace(world);
    Scratch.clear();
    const std::uint64_t now = ctx.Time.TickIndex;
    Flights->ForEachChunkIn(ctx.Partitions, [&](auto& view) {
        auto flights = view.template Write<ProjectileFlight>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
            if (flights[i].EndTick != 0 && now >= flights[i].EndTick + LingerTicks)
                Scratch.push_back(view.Entity(i));
    });
    for (const EntityId ended : Scratch)
        if (world.IsAlive(ended))
            Host.Prefabs != nullptr ? Host.Prefabs->Despawn(world, ended) : world.DestroyEntity(ended);
    ReportBeyondReach();
}

void ProjectileSystem::ReportBeyondReach()
{
    const bool reached = BeyondReachCount != ReportedBeyondReach;
    ReportedBeyondReach = BeyondReachCount;
    LoggingProvider* logging = Host.Logging;
    if (reached && ReachLog.Record() && logging != nullptr)
        logging->GetLogger<ProjectileSystem>().Warn(
            "A projectile larger than a local collision set's query reach ({} m of radius) is at a link's aperture; "
            "it meets the level's static geometry there, so an aperture set flat on a wall is solid to it",
            LocalCollisionSets::QueryShapeReach);
    if (const auto ended = ReachLog.EndPeriod(); ended.has_value() && logging != nullptr)
        logging->GetLogger<ProjectileSystem>().Warn(
            "No projectile is beyond a local collision set's query reach any more, after {} ticks", ended->Periods);
}

bool ProjectileSystem::Adopt(EntityId projectile, std::uint64_t tick)
{
    World& world = *Entities;
    const SceneInstance* instance =
        world.IsRegistered<SceneInstance>() ? world.TryGet<SceneInstance>(projectile) : nullptr;
    const AssetId prefab = instance != nullptr ? instance->Source : AssetId{};
    const std::optional<std::uint32_t> index = prefab.IsValid() ? Resolve(prefab, projectile) : std::nullopt;
    ProjectileMotion* motion = world.TryGet<ProjectileMotion>(projectile);
    ProjectileFlight* flight = world.TryGet<ProjectileFlight>(projectile);
    if (!index.has_value() || motion == nullptr || flight == nullptr)
        return false;
    motion->Definition = *index;
    flight->LaunchTick = tick;
    if (!world.HasComponent<NetReplicated>(projectile))
        world.AddComponent<NetReplicated>(projectile, NetReplicated{});
    NameNetSpawnPrefab(world, projectile, prefab);
    return true;
}

void ProjectileSystem::Fly(EntityId projectile, const FixedSimTime& now, const Gravity& worldGravity)
{
    World& world = *Entities;
    if (const ProjectileFlight* loaded = std::as_const(world).TryGet<ProjectileFlight>(projectile);
        loaded != nullptr && loaded->LaunchTick == 0 && !Adopt(projectile, now.TickIndex))
    {
        End(projectile, now.TickIndex);
        return;
    }
    const ProjectileDefinitions& definitions = world.GetResource<ProjectileDefinitions>();
    ProjectileMotion* motion = world.TryGet<ProjectileMotion>(projectile);
    const ProjectileFlight* flight = std::as_const(world).TryGet<ProjectileFlight>(projectile);
    LocalTransform* local = world.TryGet<LocalTransform>(projectile);
    if (motion == nullptr || flight == nullptr || local == nullptr || motion->Definition >= definitions.Entries.size())
    {
        End(projectile, now.TickIndex);
        return;
    }
    // Copied out of the World: a strike applies effects, and what they do to the
    // World is theirs to decide. The copy is written back when the tick is done.
    const ResolvedProjectile definition = definitions.Entries[motion->Definition];
    const Projectile& authored = definition.Definition;
    const EntityId instigator = flight->Instigator;
    ProjectileMotion state = *motion;

    if (authored.EndsWithInstigator && instigator.IsValid() && !world.IsAlive(instigator))
    {
        End(projectile, now.TickIndex);
        return;
    }

    const float dt = std::min(static_cast<float>(now.DeltaSeconds), state.Remaining);
    state.Remaining -= static_cast<float>(now.DeltaSeconds);
    const Vec3d gravity =
        GravityIn(worldGravity, GravityFrameOf(world, projectile)).Acceleration() * authored.GravityScale;

    // The tick's path is the chord of its arc: exact for a straight flight, and
    // within a tick's curvature of the arc for a falling one.
    Vec3d position = local->Value.Position;
    const Vec3d start = position;
    const Vec3d target = position + state.Velocity * dt + gravity * (0.5f * dt * dt);
    state.Velocity += gravity * dt;
    const Vec3d chord = target - start;
    float remaining = chord.Magnitude();
    const Vec3d straight = remaining > 1.0e-6f ? chord / remaining : state.Velocity.Normalized();

    bool ended = false;
    Vec3d endNormal = -straight;
    ProjectileStopKind stop = ProjectileStopKind::Expired;
    std::array<EntityId, kMostPassedPerTick> passed{};
    std::size_t passedCount = 0;
    const float path = remaining;
    // One link a tick: once refused, the rest of the tick meets every aperture as solid.
    std::span<const ResolvedLink> links = ActiveLinksOf(world);
    std::optional<LinkPassage> crossed;
    Vec3d direction = straight;
    while (remaining > 0.0f && !ended)
    {
        const Swept swept = Sweep(state, definition, instigator, position, direction, remaining,
                                  std::span(passed.data(), passedCount), links, crossed ? &*crossed : nullptr);
        if (swept.BeyondReach)
            ++BeyondReachCount;
        if (swept.Through)
        {
            links = {};
            const LinkPassage& through = *swept.Through;
            if (!CrossLink(projectile, state, through, (path - remaining + through.Distance) / path))
                continue;
            links = ActiveLinksOf(world);
            crossed = through;
            position = through.Exit;
            direction = through.ExitDirection;
            const float onward = std::max(remaining - through.Distance, 0.0f);
            remaining = ShortOfAnotherAperture(world, through, position, direction, onward);
            if (remaining < onward)
                continue;
        }
        const std::optional<Contact>& contact = swept.Met;
        if (!contact.has_value())
        {
            position += direction * remaining;
            break;
        }
        position += direction * contact->Distance;
        remaining -= contact->Distance;

        if (contact->Entity.IsValid() && definition.Definition.Ignores.IsValid() && [&] {
                const GameplayTagContainer* tags =
                    std::as_const(world).TryGet<GameplayTagContainer>(contact->Entity);
                return tags != nullptr && tags->HasExact(definition.Definition.Ignores);
            }())
        {
            if (passedCount == passed.size())
            {
                position += direction * remaining;
                break;
            }
            passed[passedCount++] = contact->Entity;
            continue;
        }

        const bool passes = contact->Entity.IsValid() && definition.Definition.PassesThrough.IsValid() && [&] {
            const GameplayTagContainer* tags =
                std::as_const(world).TryGet<GameplayTagContainer>(contact->Entity);
            return tags != nullptr && tags->HasExact(definition.Definition.PassesThrough);
        }();
        (void)Strike(projectile, state, definition, instigator, *contact, now);
        if (!world.IsAlive(projectile))
            return;
        if (passes && state.HitCount < authored.MaxHits)
        {
            const float step = std::min(remaining, kPassThroughStep);
            position += direction * step;
            remaining -= step;
            continue;
        }
        ended = true;
        endNormal = contact->Normal;
        stop = contact->Level ? ProjectileStopKind::Level : ProjectileStopKind::Struck;
        Splash(state, definition, instigator, position, endNormal, now);
    }

    // A lifetime that is a whole number of ticks leaves rounding behind, not a
    // flight: what is left is less than any step could use.
    if (!ended && state.Remaining <= kSpentLifetime)
    {
        ended = true;
        if (authored.SplashOnExpire)
            Splash(state, definition, instigator, position, -direction, now);
        Cue(instigator, projectile, definition.Definition.ImpactCue, position, -direction, EntityId{}, now.TickIndex);
    }

    if (!world.IsAlive(projectile))
        return;
    local = world.TryGet<LocalTransform>(projectile);
    motion = world.TryGet<ProjectileMotion>(projectile);
    if (local == nullptr || motion == nullptr)
        return;
    position = KeptInFrontOfExit(world, crossed, position);
    *motion = state;
    local->Value.Position = position;
    if (state.Velocity.SqrMagnitude() > 1.0e-10f)
        local->Value.Rotation = TurnFacingToward(local->Value.Rotation, state.Velocity.Normalized());
    if (ended)
    {
        world.GetResource<ProjectileStops>().Entries.push_back(
            ProjectileStop{ .Projectile = projectile, .Kind = stop, .Point = position, .Normal = endNormal });
        End(projectile, now.TickIndex);
    }
}

ProjectileSystem::Swept ProjectileSystem::Sweep(const ProjectileMotion& motion, const ResolvedProjectile& definition,
                                                EntityId instigator, const Vec3d& from, const Vec3d& direction,
                                                float distance, std::span<const EntityId> passed,
                                                std::span<const ResolvedLink> links, const LinkPassage* crossed)
{
    std::array<EntityId, kProjectileMaxHits + 1 + kMostPassedPerTick> ignored{};
    std::size_t count = 0;
    if (instigator.IsValid())
        ignored[count++] = instigator;
    for (std::uint8_t i = 0; i < motion.HitCount; ++i)
        ignored[count++] = motion.Hits[i];
    for (const EntityId entity : passed)
        ignored[count++] = entity;
    const PhysicsQueryFilter filter{ .IncludeTriggers = false,
                                     .IgnoreEntities = { ignored.data(), count },
                                     .IncludeCharacters = definition.Definition.HitsCharacters,
                                     .Collision = kShotQuery };

    const PhysicsQueries queries(*Host.Physics);
    const ResolvedLinks* resolved = crossed != nullptr ? Entities->TryGetResource<ResolvedLinks>() : nullptr;
    const ResolvedLink* exited = resolved != nullptr ? resolved->Find(crossed->Id) : nullptr;
    Swept swept;
    RaycastHit hit;
    if (definition.Definition.Radius > 0.0f)
    {
        const CollisionShape sphere = CollisionShape::MakeSphere(definition.Definition.Radius);
        const LinkedSweepHit sweep = exited != nullptr
            ? SweepShapeFromLinkExit(queries, links, *exited, crossed->Entered, Host.LocalCollision, sphere, from,
                                     Quatf::Identity(), direction, distance, filter)
            : SweepShapeThroughLinks(queries, links, Host.LocalCollision, sphere, from, Quatf::Identity(), direction,
                                     distance, filter);
        swept.Through = sweep.Through;
        swept.BeyondReach = sweep.BeyondReach;
        hit = RaycastHit{ .Hit = sweep.Hit.Hit,
                          .Entity = sweep.Hit.Entity,
                          .Distance = std::clamp(sweep.Hit.Fraction, 0.0f, 1.0f) * distance,
                          .Point = sweep.Hit.Point,
                          .Normal = sweep.Hit.Normal,
                          .SurfaceKind = sweep.Hit.SurfaceKind,
                          .Region = sweep.Hit.Region,
                          .OnStaticBody = sweep.Hit.OnStaticBody };
    }
    else
    {
        const LinkedRaycastHit ray = exited != nullptr
            ? RaycastFromLinkExit(queries, links, *exited, crossed->Entered, Host.LocalCollision, from, direction, distance,
                                  filter)
            : RaycastThroughLinks(queries, links, Host.LocalCollision, from, direction, distance, filter);
        swept.Through = ray.Through;
        swept.BeyondReach = ray.BeyondReach;
        hit = ray.Hit;
    }
    if (hit.Hit)
    {
        const Vec3d resumed = swept.Through ? swept.Through->Exit : from;
        const Vec3d heading = swept.Through ? swept.Through->ExitDirection : direction;
        const float entered = swept.Through ? swept.Through->Distance : 0.0f;
        swept.Met = Contact{ .Entity = hit.Entity,
                             .Distance = std::max(hit.Distance - entered, 0.0f),
                             .Point = hit.Point,
                             .Normal = hit.Normal,
                             .SurfaceKind = hit.SurfaceKind,
                             .Region = hit.Region,
                             .Level = StruckLevel(*Entities, hit),
                             .From = resumed,
                             .Direction = heading };
    }
    return swept;
}

bool ProjectileSystem::CrossLink(EntityId projectile, ProjectileMotion& state, const LinkPassage& through,
                                 float fraction)
{
    World& world = *Entities;
    const ResolvedLinks* resolved = std::as_const(world).TryGetResource<ResolvedLinks>();
    const ResolvedLink* link = resolved != nullptr ? resolved->Find(through.Id) : nullptr;
    ProjectileMotion* motion = world.TryGet<ProjectileMotion>(projectile);
    if (link == nullptr || motion == nullptr)
        return false;
    const CrossingEnd entered = CrossingEndOf(EndOf(*link, through.Entered));
    const CrossingAdmission admitted = AdmitCrossing(world, projectile, entered);
    if (admitted.Refusal != CrossingRefusal::None)
        return false;
    // The velocity the tick reached, so the relocation's own rule turns it.
    motion->Velocity = state.Velocity;
    RigidRelocation relocation = RelocationThrough(world, *link, through.Entered);
    relocation.TickFraction = std::clamp(fraction, 0.0f, 1.0f);
    if (RelocateThroughLink(world, projectile, relocation, entered, admitted).Outcome != RelocationOutcome::Relocated)
        return false;
    state.Velocity = std::as_const(world).TryGet<ProjectileMotion>(projectile)->Velocity;
    return true;
}

bool ProjectileSystem::Strike(EntityId projectile, ProjectileMotion& motion, const ResolvedProjectile& definition,
                              EntityId instigator, const Contact& contact, const FixedSimTime& now)
{
    World& world = *Entities;
    Cue(instigator, projectile, definition.Definition.ImpactCue, contact.Point, contact.Normal, contact.Entity, now.TickIndex);
    // Level geometry with no entity of its own takes nothing and is told nothing.
    if (!contact.Entity.IsValid() || !world.IsAlive(contact.Entity) || Struck(motion, contact.Entity)
        || motion.HitCount >= kProjectileMaxHits)
        return false;
    motion.Hits[motion.HitCount++] = contact.Entity;
    ++StrikeCount;

    const EntityId target = contact.Entity;
    const GameplayTagId part = Regions.RegionStruck(world, { .Target = target,
                                                             .Region = contact.Region,
                                                             .From = contact.From,
                                                             .Direction = contact.Direction,
                                                             .Distance = contact.Distance });
    ApplyEffects(motion.Magnitude, definition, target, EffectId{}, now,
                 EffectSource{ .Instigator = instigator,
                               .Point = contact.Point,
                               .Direction = contact.Direction,
                               .HasPoint = true,
                               .HasDirection = true },
                 HitScale(definition, target, part));
    if (Host.Responses != nullptr)
        (void)Host.Responses->Deliver(target, ProjectileHit{ .Instigator = instigator,
                                                            .Projectile = projectile,
                                                            .Kind = definition.Definition.HitKind,
                                                            .Point = contact.Point,
                                                            .Normal = contact.Normal,
                                                            .Region = part,
                                                            .SurfaceKind = contact.SurfaceKind });
    return true;
}

float ProjectileSystem::HitScale(const ResolvedProjectile& definition, EntityId target, GameplayTagId region)
{
    if (!definition.HitScale.IsValid() || Host.Queries == nullptr)
        return 1.0f;
    ScaleArguments.Resize(3);
    ScaleArguments.Set(0, AuthoredValue::Entity(target));
    ScaleArguments.Set(1, AuthoredValue::Tag(region));
    ScaleArguments.Set(2, AuthoredValue::Tag(definition.Definition.HitKind));
    double scale = 1.0;
    if (Host.Queries->Evaluate(definition.HitScale, ScaleArguments.Values(), ScaleAnswer) != AuthoredQueryStatus::Value
        || !ScaleAnswer.TryGetFloat(scale) || !std::isfinite(scale) || scale < 0.0)
        return 1.0f;
    return static_cast<float>(scale);
}

void ProjectileSystem::ApplyEffects(float magnitude, const ResolvedProjectile& definition, EntityId target,
                                    EffectId override, const FixedSimTime& now, const EffectSource& source,
                                    float scale)
{
    World& world = *Entities;
    if (!world.IsAlive(target) || !world.HasComponent<AttributeSet>(target))
        return;
    if (override.IsValid())
    {
        (void)ApplyEffect(world, target, override, now, LeaseOwner{}, 1.0f, source);
        return;
    }
    if (definition.HitEffect.IsValid())
        (void)ApplyEffect(world, target, definition.HitEffect, now, LeaseOwner{}, scale, source);
    if (definition.ScaledEffect.IsValid() && magnitude > 0.0f && world.IsAlive(target))
        (void)ApplyEffect(world, target, definition.ScaledEffect, now, LeaseOwner{}, magnitude * scale, source);
}

void ProjectileSystem::Splash(ProjectileMotion& motion, const ResolvedProjectile& definition, EntityId instigator,
                              const Vec3d& point, const Vec3d& normal, const FixedSimTime& now)
{
    const float radius = definition.Definition.SplashRadius * motion.SplashScale;
    if (radius <= 0.0f || Host.Physics == nullptr)
        return;
    World& world = *Entities;
    std::array<EntityId, 1> self{ instigator };
    const PhysicsQueryFilter filter{ .IncludeTriggers = false,
                                     .IgnoreEntities = { self.data(), instigator.IsValid() ? 1u : 0u },
                                     .IncludeCharacters = definition.Definition.HitsCharacters,
                                     .Collision = kShotQuery };
    const PhysicsQueries queries(*Host.Physics);
    Overlaps.clear();
    queries.OverlapShape(CollisionShape::MakeSphere(radius), point, Quatf::Identity(), Overlaps, filter);

    for (const EntityId target : Overlaps)
    {
        if (!world.IsAlive(target) || Struck(motion, target) || motion.HitCount >= kProjectileMaxHits)
            continue;
        const WorldTransform* pose = std::as_const(world).TryGet<WorldTransform>(target);
        if (pose == nullptr)
            continue;
        if (definition.Definition.SplashNeedsSight)
        {
            const Vec3d from = point + normal * kSightLift;
            const Vec3d delta = pose->Value.Position - from;
            const float length = delta.Magnitude();
            if (length > 1.0e-3f)
            {
                const RaycastHit hit = queries.Raycast(from, delta / length, length, filter);
                if (hit.Hit && hit.Entity != target)
                    continue;
            }
        }
        motion.Hits[motion.HitCount++] = target;
        // From the blast's centre, so a splash pushes outward.
        ApplyEffects(motion.Magnitude, definition, target, definition.SplashEffect, now,
                     EffectSource{ .Instigator = instigator, .Point = point, .HasPoint = true });
    }
}

void ProjectileSystem::Cue(EntityId instigator, EntityId projectile, GameplayTagId cue, const Vec3d& point,
                           const Vec3d& normal, EntityId target, std::uint64_t tick)
{
    constexpr std::uint16_t kProjectileCues = 0x5052;
    AppendSourcedCue(*Entities, instigator, kProjectileCues, projectile,
                     AbilityCueEntry{ .Cue = cue, .Tick = tick, .Point = point, .Normal = normal, .Target = target });
}

void ProjectileSystem::Recall(EntityId projectile, std::uint64_t tick)
{
    if (Entities->IsAlive(projectile) && Entities->HasComponent<ProjectileMotion>(projectile))
        End(projectile, tick);
}

void ProjectileSystem::End(EntityId projectile, std::uint64_t tick)
{
    World& world = *Entities;
    if (ProjectileFlight* flight = world.TryGet<ProjectileFlight>(projectile))
        flight->EndTick = std::max<std::uint64_t>(tick, 1);
    Show(projectile, false);
    if (world.HasComponent<ProjectileMotion>(projectile))
        world.RemoveComponent<ProjectileMotion>(projectile);
    if (IsKeptWithZone(world, projectile))
        world.RemoveComponent<KeptWithZone>(projectile);
}

void ProjectileSystem::Present(FixedLogicContext& ctx)
{
    // Without a shared clock there is no telling which authority tick this
    // machine is drawing, so mirrored projectiles are drawn as they arrive.
    std::optional<std::uint64_t> presented;
    if (Host.Clock != nullptr && Host.Interpolation != nullptr && Host.Clock->HasEstimate())
        presented = Host.Interpolation->PresentedAuthorityTick(*Host.Clock, ctx.Time.TickIndex);

    World& world = *Entities;
    if (!Flights)
        Flights.emplace(world);
    Scratch.clear();
    Flights->ForEachChunkIn(ctx.Partitions, [&](auto& view) {
        auto flights = view.template Write<ProjectileFlight>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            const ProjectileFlight& flight = flights[i];
            const bool shown = presented.has_value()
                ? *presented >= flight.LaunchTick && (flight.EndTick == 0 || *presented <= flight.EndTick)
                : flight.EndTick == 0;
            if (shown != flight.Shown)
                Scratch.push_back(view.Entity(i));
        }
    });
    for (const EntityId projectile : Scratch)
        if (const ProjectileFlight* flight = std::as_const(world).TryGet<ProjectileFlight>(projectile))
        {
            // A mirrored projectile arrives with what replicates and what its
            // prefab holds; its pose comes each tick from interpolation, and is
            // drawn between ticks from here on. Snapped the first time, so it
            // does not streak from where it was built.
            const bool shown = !flight->Shown;
            if (!world.HasComponent<WorldTransformHistory>(projectile))
            {
                world.AddComponent<WorldTransformHistory>(projectile, WorldTransformHistory{});
                RequestTransformHistorySnap(world, projectile);
            }
            Show(projectile, shown);
        }
}

void ProjectileSystem::Show(EntityId projectile, bool shown)
{
    World& world = *Entities;
    ProjectileFlight* flight = world.TryGet<ProjectileFlight>(projectile);
    if (flight == nullptr)
        return;
    flight->Shown = shown;

    auto apply = [&](EntityId entity) {
        if (world.IsRegistered<StaticMeshComponent>())
            if (StaticMeshComponent* mesh = world.TryGet<StaticMeshComponent>(entity))
                mesh->Visible = shown;
        if (world.IsRegistered<SkinnedMeshComponent>())
            if (SkinnedMeshComponent* mesh = world.TryGet<SkinnedMeshComponent>(entity))
                mesh->Visible = shown;
        if (world.IsRegistered<ParticleEmitterComponent>())
            if (ParticleEmitterComponent* emitter = world.TryGet<ParticleEmitterComponent>(entity))
                emitter->Active = shown;
    };
    const SceneInstance* group = world.IsRegistered<SceneInstance>()
        ? std::as_const(world).TryGet<SceneInstance>(projectile)
        : nullptr;
    const SceneInstanceIndex* index = world.TryGetResource<SceneInstanceIndex>();
    if (group != nullptr && index != nullptr && !index->Entities(group->Id).empty())
    {
        for (const EntityId member : index->Entities(group->Id))
            apply(member);
        return;
    }
    apply(projectile);
}

void ProjectileSystem::SetCapacity(std::size_t capacity)
{
    Entities->GetResource<ProjectileCount>().Capacity = capacity;
}

void ProjectileSystem::RegisterConsole(ConsoleRegistry& console)
{
    (void)console.RegisterCVar({
        .Name = "projectile.capacity",
        .Owner = "engine",
        .Type = CVarType::Int,
        .DefaultValue = static_cast<std::int64_t>(kProjectileDefaultCapacity),
        .CurrentValue = static_cast<std::int64_t>(GetCapacity()),
        .Flags = CVarFlags::None,
        .Help = "How many projectiles may be in flight at once. A launch past it is refused.",
        .Source = { "engine" },
        .Min = 1.0,
        .Max = 65536.0,
        .OnChange = [this](const CVarChangeContext& ctx) {
            SetCapacity(static_cast<std::size_t>(std::get<std::int64_t>(ctx.NewValue)));
        },
    });
    (void)console.RegisterCVar({
        .Name = "projectile.linger_ticks",
        .Owner = "engine",
        .Type = CVarType::Int,
        .DefaultValue = static_cast<std::int64_t>(LingerTicks),
        .CurrentValue = static_cast<std::int64_t>(LingerTicks),
        .Flags = CVarFlags::None,
        .Help = "Ticks an ended projectile is kept, hidden and inert, so that its end reaches every peer "
                "before it goes. Below the snapshot interval a short flight can end unseen.",
        .Source = { "engine" },
        .Min = 0.0,
        .Max = 600.0,
        .OnChange = [this](const CVarChangeContext& ctx) {
            SetLingerTicks(static_cast<std::uint32_t>(std::get<std::int64_t>(ctx.NewValue)));
        },
    });
}

ProjectileSystem& RegisterProjectileSystem(EngineSchedule& schedule, World& world,
                                           const ProjectileSystem::Services& services)
{
    return schedule.Register<ProjectileSystem>(world, services);
}

void ReplicationCodec<ProjectileFlight>::ToWire(const ReplicationWireContext& context, const ProjectileFlight& flight,
                                                ProjectileFlightWire& wire)
{
    wire = ProjectileFlightWire{ .Instigator = context.WireEntity(flight.Instigator),
                                 .LaunchTick = flight.LaunchTick,
                                 .EndTick = flight.EndTick };
}

void ReplicationCodec<ProjectileFlight>::FromWire(const ReplicationWireContext& context,
                                                  const ProjectileFlightWire& wire, ProjectileFlight& flight)
{
    flight.Instigator = context.LocalEntity(wire.Instigator);
    flight.LaunchTick = wire.LaunchTick;
    flight.EndTick = wire.EndTick;
}
