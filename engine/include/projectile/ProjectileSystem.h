#pragma once

#include <authored/AuthoredQueryId.h>
#include <core/assets/AssetId.h>
#include <core/logging/RepeatedFailureLog.h>
#include <ecs/EntityId.h>
#include <ecs/Query.h>
#include <effects/EffectId.h>
#include <effects/EffectSource.h>
#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>
#include <math/geometry/3d/Ray3d.h>
#include <physics/LinkedPhysicsQueries.h>
#include <projectile/Projectile.h>
#include <projectile/ProjectileState.h>
#include <strike/StrikeDelivery.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class AssetSystem;
class AuthoredEventDispatcher;
class AuthoredQueryDispatcher;
class ConsoleRegistry;
class INetPrefabSpawner;
class LocalCollisionSets;
class LoggingProvider;
class NetTickEstimator;
class PhysicsWorld;
class ReplicationInterpolation;
class World;
struct FixedLogicContext;
struct FixedSimTime;
struct Gravity;
struct WorldTransform;

// A prefab's Projectile with its names resolved: what a flight reads every tick.
struct ResolvedProjectile
{
    AssetId Prefab{};
    Projectile Definition{};
    EffectId HitEffect{};
    EffectId ScaledEffect{};
    EffectId SplashEffect{};
    AuthoredQueryHandle HitScale{};
};

enum class ProjectileStopKind : std::uint8_t
{
    // Stopped against something that lives or moves.
    Struck,
    // Stopped against level geometry: a body nothing moves or hurts.
    Level,
    Expired,
};

// How one projectile ended, for what was following it.
struct ProjectileStop
{
    EntityId Projectile{};
    ProjectileStopKind Kind = ProjectileStopKind::Expired;
    Vec3d Point = Vec3d::Zero();
    Vec3d Normal = Vec3d::Zero();
};

// The projectiles that ended on this authority tick, rewritten every tick.
struct ProjectileStops
{
    std::vector<ProjectileStop> Entries;

    [[nodiscard]] const ProjectileStop* Find(EntityId projectile) const
    {
        const auto found = std::ranges::find(Entries, projectile, &ProjectileStop::Projectile);
        return found != Entries.end() ? &*found : nullptr;
    }
};

// Every prefab launched in this World, resolved once. A resource rather than the
// system's own so a flight's index into it survives whatever holds the system.
struct ProjectileDefinitions
{
    std::vector<ResolvedProjectile> Entries;
    std::unordered_map<AssetId, std::uint32_t> ByPrefab;
};

// One launch. Origin and direction are given in the space the instigator stands in, as
// though no opening lay between them: Launch asks where the shot starts itself
// (zone/OwnedRay.h). The direction need not be normalized.
struct ProjectileLaunch
{
    AssetId Prefab{};
    EntityId Instigator{};
    Vec3d Origin = Vec3d::Zero();
    Vec3d Direction = Vec3d::Forward();
    // The tick it is launched on, which is the first tick it flies.
    std::uint64_t Tick = 0;
    // Half-angle of the cone the direction is scattered within, in degrees.
    float SpreadDegrees = 0.0f;
    // Picks the scatter. The same seed scatters the same way on every machine.
    std::uint64_t Seed = 0;
    float SpeedScale = 1.0f;
    float Magnitude = 0.0f;
    float SplashScale = 1.0f;
    // Metres it may fly before its time runs out; zero leaves it to its lifetime.
    float MaxDistance = 0.0f;
};

enum class ProjectileLaunchResult : std::uint8_t
{
    Launched,
    // Not the simulation authority, no physics, or an instigator or aim that is
    // not usable.
    Refused,
    // As many projectiles as projectile.capacity allows are already in flight.
    Full,
    // The prefab is not one this build has, has no single root, does not carry a
    // Projectile, or names an effect or tag nobody declared.
    Unresolved,
};

[[nodiscard]] std::string_view ProjectileLaunchResultName(ProjectileLaunchResult result);

// Projectiles in flight in `world`; zero in a World that has never launched one.
[[nodiscard]] std::size_t ProjectilesInFlight(const World& world);
// How many may be in flight in `world` at once (projectile.capacity): a launch
// while ProjectilesInFlight is at it is Full. The default in a World with no
// projectile system.
[[nodiscard]] std::size_t ProjectileCapacity(const World& world);

//=============================================================================
// ProjectileSystem
//
// Launches projectiles and, on the simulation authority, flies them: each tick
// a projectile sweeps its sphere along its path against bodies and character
// capsules, strikes what it meets in order, passes through what its tag lets it,
// and ends against anything else or when its time runs out -- splashing if it
// was made to. Every consequence is the authority's: effects, the projectile.hit
// delivery and the impact cue.
//
// On every other machine it only presents. A mirrored projectile's meshes are
// drawn while the tick this machine is presenting falls between its launch and
// its end, so a world drawn in the past shows the projectile only where it was.
// See docs/gameplay/projectiles.md.
//=============================================================================
class ProjectileSystem
{
public:
    struct Services
    {
        // Required for flight; without it nothing launches.
        const PhysicsWorld* Physics = nullptr;
        // The static geometry at link apertures; without it a flight meets the level's there.
        const LocalCollisionSets* LocalCollision = nullptr;
        // Builds the prefab. The engine passes its replicated spawner, the same
        // one a client builds the mirrored prefab with.
        INetPrefabSpawner* Prefabs = nullptr;
        // Resolves a prefab named by path. Without it only AssetIds launch.
        AssetSystem* Assets = nullptr;
        // Where strikes are delivered; none in a host without responses.
        AuthoredEventDispatcher* Events = nullptr;
        // How a client knows which authority tick it is presenting. Absent on a
        // machine that is never a client.
        const NetTickEstimator* Clock = nullptr;
        const ReplicationInterpolation* Interpolation = nullptr;
        ConsoleRegistry* Console = nullptr;
        LoggingProvider* Logging = nullptr;
        // Answers a projectile's hit scale query; without it every strike applies as authored.
        const AuthoredQueryDispatcher* Queries = nullptr;
    };

    ProjectileSystem(World& world, const Services& services);

    // The authority's only. Builds the prefab in the zone it starts in, on the side of a link its origin
    // really is (zone/OwnedRay.h), oriented along its path, falling the way its instigator falls
    // there, and marks it for replication.
    EntityId Launch(const ProjectileLaunch& launch, ProjectileLaunchResult* result = nullptr);
    // The prefab a path names, or an invalid id when nothing resolves it.
    [[nodiscard]] AssetId PrefabOf(std::string_view path) const;
    // By the id a binding compiled to, else by the path it still names.
    [[nodiscard]] AssetId PrefabOf(const AssetRef& reference) const;
    // What a prefab's Projectile is authored with, launched yet or not, as its
    // speed is what an aim leads by. None when the prefab does not load or is no
    // projectile. Decodes it every time: a caller that asks every tick keeps the answer.
    [[nodiscard]] std::optional<Projectile> AuthoredOf(AssetId prefab) const;
    // Ends a flight where it is, striking nothing more and reporting no stop.
    void Recall(EntityId projectile, std::uint64_t tick);

    void FixedLogic(FixedLogicContext& ctx);
    [[nodiscard]] const World& GetWorld() const { return *Entities; }

    // The most in flight at once, and the ticks an ended projectile is kept so
    // that its end reaches every peer (projectile.capacity, projectile.linger_ticks).
    void SetCapacity(std::size_t capacity);
    [[nodiscard]] std::size_t GetCapacity() const { return ProjectileCapacity(*Entities); }
    void SetLingerTicks(std::uint32_t ticks) { LingerTicks = ticks; }
    [[nodiscard]] std::uint32_t GetLingerTicks() const { return LingerTicks; }

    // Diagnostics.
    [[nodiscard]] std::uint64_t Launched() const { return LaunchCount; }
    [[nodiscard]] std::uint64_t Strikes() const { return StrikeCount; }
    [[nodiscard]] std::uint64_t Refusals() const { return RefusalCount; }
    // Sweeps that reached an aperture they could not meet the local collision set of, because
    // the projectile's sphere is larger than LocalCollisionSets::QueryShapeReach.
    [[nodiscard]] std::uint64_t BeyondReach() const { return BeyondReachCount; }

private:
    struct Contact
    {
        EntityId Entity{};
        // From where the sweep resumed. Zero for a sphere that met geometry a set carried before
        // its centre reached the aperture: its flight resumes at the exit, not behind it.
        float Distance = 0.0f;
        Vec3d Point = Vec3d::Zero();
        Vec3d Normal = Vec3d::Zero();
        GameplayTagId SurfaceKind{};
        // The part of a body made of parts it met; none for any other body.
        GameplayTagId Region{};
        bool Level = false;
        // The swept path, which placed hit regions are resolved along.
        Vec3d From = Vec3d::Zero();
        Vec3d Direction = Vec3d::Forward();
    };

    struct Swept
    {
        // Distance from where the sweep resumed past the link, when it passed one.
        std::optional<Contact> Met;
        std::optional<LinkPassage> Through;
        bool BeyondReach = false;
    };

    struct Flight
    {
        EntityId Projectile{};
        const ResolvedProjectile& Definition;
        EntityId Instigator{};
        const FixedSimTime& Now;
    };

    // The last thing that stopped or was passed by a ray of a front this tick.
    struct FrontStop
    {
        Vec3d Position = Vec3d::Zero();
        Vec3d Normal = Vec3d::Zero();
        ProjectileStopKind Kind = ProjectileStopKind::Expired;
        bool LevelShown = false;
    };
    // Ignored entities one tick's path may pass; a path crossing more flies on.
    static constexpr std::size_t kMostPassedPerTick = 8;

    // Where a tick's flight left a projectile.
    struct Flown
    {
        Vec3d Position = Vec3d::Zero();
        Vec3d Direction = Vec3d::Forward();
        Vec3d EndNormal = Vec3d::Zero();
        std::optional<LinkPassage> Crossed = std::nullopt;
        ProjectileStopKind Stop = ProjectileStopKind::Expired;
        bool Ended = false;
    };

    std::optional<std::uint32_t> Resolve(AssetId prefab, EntityId root);
    // A projectile a load made: its definition resolved again and its launch tick the tick it is loaded on.
    bool Adopt(EntityId projectile, std::uint64_t tick);
    void Fly(EntityId projectile, const FixedSimTime& now, const Gravity& worldGravity);
    // Its time ran out at `at`.
    void EndPath(const Flight& flight, ProjectileMotion& state, const Vec3d& at, const Vec3d& back);
    // One tick along `direction`. Neither answers for a projectile that a strike of its own removed.
    std::optional<Flown> FlyPath(const Flight& flight, ProjectileMotion& state, const Vec3d& start,
                                 const Vec3d& direction, float length);
    std::optional<Flown> FlyFront(const Flight& flight, ProjectileMotion& state, const Vec3d& start,
                                  const Quatf& facing, const Vec3d& direction, float length);
    // One ray of a front. True while nothing has stopped it. Only the ray that is the front's `path` takes it through a
    // link; another stops there.
    bool FlyRay(const Flight& flight, ProjectileMotion& state, const Ray3d& along, float length, Flown* path,
                FrontStop& last);
    // Strikes what a ray of a front met, unless another ray has. True when the ray goes on through it.
    bool MeetWithRay(const Flight& flight, ProjectileMotion& state, const Contact& contact, FrontStop& last);
    [[nodiscard]] bool Carries(EntityId entity, GameplayTagId tag) const;
    // The nearest thing the sphere meets along `direction` within `distance`, through one of `links`, or
    // on from the exit of the link it `crossed` this tick.
    Swept Sweep(std::span<const EntityId> struck, const ResolvedProjectile& definition, EntityId instigator,
                const Vec3d& from, const Vec3d& direction, float distance, std::span<const EntityId> passed,
                std::span<const ResolvedLink> links, const LinkPassage* crossed);
    // Relocates the projectile `fraction` of the way through the tick, turning
    // `state`'s velocity with it. False, with nothing changed, when it refused.
    bool CrossLink(EntityId projectile, ProjectileMotion& state, const LinkPassage& through, float fraction);
    // Strikes `target`: its effects, its delivery, the cue. False if it was struck before.
    bool Strike(EntityId projectile, ProjectileMotion& motion, const ResolvedProjectile& definition,
                EntityId instigator, const Contact& contact, const FixedSimTime& now);
    void ApplyEffects(float magnitude, const ResolvedProjectile& definition, EntityId target,
                      EffectId override, const FixedSimTime& now, const EffectSource& source);
    void Splash(ProjectileMotion& motion, const ResolvedProjectile& definition, EntityId instigator,
                const Vec3d& point, const Vec3d& normal, const FixedSimTime& now);
    void Cue(EntityId instigator, EntityId projectile, GameplayTagId cue, const Vec3d& point, const Vec3d& normal,
             EntityId target, std::uint64_t tick);
    void End(EntityId projectile, std::uint64_t tick);
    void Present(FixedLogicContext& ctx);
    void Show(EntityId projectile, bool shown);
    void RegisterConsole(ConsoleRegistry& console);
    // Logs when a run of ticks with sweeps beyond reach starts and ends; once a tick, after the flights.
    void ReportBeyondReach();

    World* Entities;
    Services Host;
    std::uint32_t LingerTicks = 8;

    std::optional<Query<Read<ProjectileMotion>>> Flying;
    std::optional<Query<Read<ProjectileFlight>>> Flights;
    // Reused every tick: gathered before anything is struck, because a strike
    // can apply effects that make structural changes.
    std::vector<EntityId> Scratch;
    std::vector<EntityId> Overlaps;
    StrikeDelivery Delivery;

    // The last tick flown, so a launch made without a tick (a console command)
    // is stamped with the one about to fly.
    std::uint64_t LastTick = 0;
    std::uint64_t LaunchCount = 0;
    std::uint64_t StrikeCount = 0;
    std::uint64_t RefusalCount = 0;
    std::uint64_t BeyondReachCount = 0;
    std::uint64_t ReportedBeyondReach = 0;
    RepeatedFailureLog ReachLog;
};

// Registers the system and its ordering against the ability pass, after the
// game's systems: projectiles fly the tick they are launched on.
ProjectileSystem& RegisterProjectileSystem(class EngineSchedule& schedule, World& world,
                                           const ProjectileSystem::Services& services);

