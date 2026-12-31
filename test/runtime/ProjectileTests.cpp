// Projectiles as content uses them: a prefab carrying Projectile is launched,
// flown by the authority against bodies and character capsules, and what it meets
// is struck once -- its effects, its projectile.hit delivery and its cue -- or
// passed through when its tag allows, or splashed. A machine that is not the
// authority never flies or strikes; it only draws a mirrored projectile while
// the tick it is presenting lies between the projectile's launch and its end.

#include <controller/Aim.h>
#include <controller/LookOrientation.h>
#include <gtest/gtest.h>

#include "../net/StubPrefabSpawner.h"

#include <abilities/AbilityCueLog.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeSet.h>
#include <authored/AuthoredEventDispatcher.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <core/assets/AssetRef.h>
#include <core/config/EngineConfig.h>
#include <core/console/ConsoleRegistry.h>
#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <effects/EffectRegistry.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/ResponseSet.h>
#include <logic/ResponseVerbs.h>
#include <logic/Responses.h>
#include <logic/ResponsesSystem.h>
#include <net/NetReplicationComponents.h>
#include <net/NetSpawnPrefab.h>
#include <net/NetTickEstimator.h>
#include <net/ReplicationInterpolation.h>
#include <particles/ParticleEmitterComponent.h>
#include <physics/BodyParts.h>
#include <physics/PhysicsWorld.h>
#include <strike/ShotSeeds.h>
#include <strike/StrikeVerbs.h>
#include <physics/RigidBodyBinding.h>
#include <physics/CharacterMoverPool.h>
#include <physics/components/HitRegion.h>
#include <physics/components/CharacterController.h>
#include <projectile/Projectile.h>
#include <projectile/ProjectileHit.h>
#include <projectile/ProjectileState.h>
#include <projectile/ProjectileSystem.h>
#include <projectile/ProjectileVerbs.h>
#include <authored/AuthoredApi.h>
#include "GeneratedVerbCall.h"
#include <math/Angle.h>
#include <render/StaticMeshComponent.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/SimClock.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/SimulationAuthority.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>
#include <world/WorldGravity.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr double kDt = 0.1;

// Records what a response ran: the projectile.hit's kind reached a verb.
struct Recorded
{
    EntityId Target;
};

class RecordingOperation
{
public:
    explicit RecordingOperation(std::vector<Recorded>& calls)
        : Calls(calls)
    {
    }
    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        Recorded call;
        (void)invocation.Arguments->TryGetEntity(0, call.Target);
        Calls.push_back(call);
        return VerbAdmission::Accepted;
    }

private:
    std::vector<Recorded>& Calls;
};

class ProjectileFixture : public ::testing::Test
{
protected:
    void SetUp() override
    {
        ComponentRegistrar registrar(WorldState);
        RegisterEngineComponents(registrar);

        Tags = &WorldState.AddResource<GameplayTagRegistry>();
        Penetrable = *Tags->RegisterTag("Test.Penetrable");
        Charged = *Tags->RegisterTag("Test.Shot.Charged");
        Impact = *Tags->RegisterTag("Cue.Test.Impact");
        Shot = *Tags->RegisterTag("Cue.Test.Shot");
        Attributes = &WorldState.AddResource<AttributeRegistry>();
        Health = Attributes->RegisterAttribute("Health", 0.0f, 1000.0f, 100.0f);
        Effects = &WorldState.AddResource<EffectRegistry>();
        EffectDefinition damage{};
        damage.Modifiers = { { Health, ModifierOp::Add, -10.0f } };
        (void)Effects->Define("asset://effects/damage.sdata", damage);
        EffectDefinition boost{};
        boost.Modifiers = { { Health, ModifierOp::Add, -5.0f } };
        (void)Effects->Define("asset://effects/boost.sdata", boost);
        EffectDefinition burn{};
        burn.Modifiers = { { Health, ModifierOp::Add, -3.0f } };
        (void)Effects->Define("asset://effects/burn.sdata", burn);

        InstallAuthoredVocabulary(WorldState);
        Verbs = FindVerbRegistry(WorldState);
        {
            VerbRegistrationScope scope(*Verbs, "test");
            AuthoredEventRegistrationScope events(*FindAuthoredEventRegistry(WorldState), "test");
            VerbDefinition record;
            record.Name = "test.record";
            record.Arguments = EmptyVerbArguments();
            record.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "target", "Target"));
            (void)scope.Declare(std::move(record));
            DeclareResponseVocabulary(scope, events);
            DeclareAuthoredApi<ProjectileOperations>(&scope, nullptr);
            DeclareAuthoredEvent<ProjectileHit>(events);
            ASSERT_TRUE(CommitTogether(scope, events));
            AuthoredQueryRegistrationScope queries(*FindAuthoredQueryRegistry(WorldState), "test");
            AuthoredQueryDefinition scale;
            scale.Name = "test.region_scale";
            scale.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "target", "Target"));
            scale.Arguments.Children.push_back(MakeDataField(DataFieldKind::GameplayTag, "region", "Region"));
            scale.Arguments.Children.push_back(MakeDataField(DataFieldKind::GameplayTag, "kind", "Kind"));
            scale.Result.Kind = DataFieldKind::Float;
            (void)queries.Declare(std::move(scale));
            ASSERT_TRUE(queries.Commit());
        }
        Head = *Tags->RegisterTag("Test.Region.Head");
        Dispatcher = std::make_unique<VerbDispatcher>(*Verbs);
        Queries = std::make_unique<AuthoredQueryDispatcher>(*FindAuthoredQueryRegistry(WorldState));
        QueryTokens.push_back(Queries->Bind<&DoubleOnTheHead>(FindAuthoredQueryRegistry(WorldState)->Find("test.region_scale"), *this));
        Record = std::make_unique<RecordingOperation>(Calls);
        Tokens.push_back(Dispatcher->Bind(Verbs->Find("test.record"), *Record));

        Logic.Add(StoragePartitionId::Default());
        Events = std::make_unique<AuthoredEventDispatcher>(*FindAuthoredEventRegistry(WorldState),
                                                           Logging.GetLogger<AuthoredEventDispatcher>());
        Responses = &RegisterResponsesSystem(
            Schedule, WorldState,
            { .Clock = Loop, .Verbs = *Dispatcher, .Events = *Events, .Queries = Queries.get() }, Console, Logging);
        System = &RegisterProjectileSystem(Schedule, WorldState,
                                           ProjectileSystem::Services{ .Physics = &Physics,
                                                                       .Prefabs = &Prefabs,
                                                                       .Events = Events.get(),
                                                                       .Clock = &Clock,
                                                                       .Interpolation = &Interpolation,
                                                                       .Console = &Console,
                                                                       .Logging = &Logging,
                                                                       .Queries = Queries.get() });
        Schedule.After<ProjectileSystem, ResponsesSystem>();
        Launcher.emplace(WorldState, *System);
        Launched = BindAuthoredApi(Dispatcher.get(), nullptr, *Launcher);
        Striker.emplace(WorldState, Loop,
                        StrikeOperations::Services{
                            .Physics = &Physics, .Events = Events.get(), .Queries = Queries.get() });
        Schedule.Init();

        Shooter = WorldState.CreateEntity();
        WorldState.AddComponent<LocalTransform>(Shooter, LocalTransform{});
        WorldState.AddComponent<WorldTransform>(Shooter, WorldTransform{});
        WorldState.AddComponent<AbilityCueLog>(Shooter, AbilityCueLog{});
        Bolt();
    }

    void TearDown() override
    {
        Schedule.Shutdown();
        Launched.Reset();
        for (VerbBindingToken& token : Tokens)
            token.Reset();
        for (AuthoredQueryBindingToken& token : QueryTokens)
            token.Reset();
    }

    static AuthoredQueryStatus DoubleOnTheHead(const ProjectileFixture& self, std::span<const AuthoredValue> arguments,
                                               AuthoredValue& result)
    {
        GameplayTagId region;
        (void)arguments[1].TryGetTag(region);
        result = AuthoredValue::Float(region == self.Head ? 2.0 : 1.0);
        return AuthoredQueryStatus::Value;
    }

    // A part of `owner` named Head, placed in the world where it is.
    void HeadOf(EntityId owner, const Vec3d& centre, float radius)
    {
        const EntityId part = WorldState.CreateEntity();
        WorldState.AddComponent<LocalTransform>(part, LocalTransform{ Transform3f{ centre, Quatf::Identity(), Vec3d::One() } });
        WorldState.AddComponent<WorldTransform>(part, WorldTransform{ Transform3f{ centre, Quatf::Identity(), Vec3d::One() } });
        WorldState.AddComponent<Parent>(part, Parent{ owner });
        HitRegion region;
        region.Region = Head;
        region.Shape = CollisionShape::MakeSphere(radius);
        WorldState.AddComponent<HitRegion>(part, region);
    }

    // The prefab the test launches, built the way a scene prefab is: a root with
    // a pose, a mesh and the projectile. Each shape is a prefab of its own, as two
    // differently authored projectiles are.
    void Bolt(std::function<void(Projectile&)> shape = {})
    {
        Prefab = AssetId{ 0xB0170000ull + ++Shapes };
        Projectile projectile;
        projectile.Speed = 10.0f;
        projectile.Radius = 0.1f;
        projectile.Lifetime = 2.0f;
        projectile.HitEffect = "asset://effects/damage.sdata";
        projectile.ImpactCue = Impact;
        projectile.HitKind = Charged;
        if (shape)
            shape(projectile);
        Prefabs.Register(Prefab, [projectile, trailed = Trailed](World& world, StoragePartitionId partition) {
            const EntityId root = world.CreateEntity(partition);
            world.AddComponent<LocalTransform>(root, LocalTransform{});
            world.AddComponent<WorldTransform>(root, WorldTransform{});
            world.AddComponent<StaticMeshComponent>(root, StaticMeshComponent{});
            world.AddComponent<Projectile>(root, projectile);
            if (trailed)
                world.AddComponent<ParticleEmitterComponent>(root, ParticleEmitterComponent{});
            return std::vector<EntityId>{ root };
        });
    }

    EntityId Placed(const Vec3d& centre)
    {
        const EntityId entity = WorldState.CreateEntity();
        WorldState.AddComponent<LocalTransform>(entity, LocalTransform{ Transform3f{ centre, Quatf::Identity(),
                                                                                     Vec3d::One() } });
        WorldState.AddComponent<WorldTransform>(entity, WorldTransform{ Transform3f{ centre, Quatf::Identity(),
                                                                                     Vec3d::One() } });
        return entity;
    }

    EntityId Living(const Vec3d& centre)
    {
        const EntityId entity = Placed(centre);
        WorldState.AddComponent<AttributeSet>(entity, AttributeSet{});
        (void)WorldState.TryGet<AttributeSet>(entity)->Add(Health, 100.0f);
        return entity;
    }

    // A static box with an entity of its own, which can carry attributes and tags.
    EntityId Box(const Vec3d& centre, const Vec3d& half, bool damageable = true,
                 CollisionFilter collision = kWorldCollision, GameplayTagId surface = {})
    {
        const EntityId entity = damageable ? Living(centre) : Placed(centre);
        BodyDesc body;
        body.Shape = CollisionShape::MakeBox(half);
        body.Position = centre;
        body.Motion = BodyMotion::Static;
        body.Layer = CollisionLayer::Static;
        body.UserData = PackEntity(entity);
        body.Collision = collision;
        body.SurfaceKind = surface;
        (void)Physics.AddBody(body);
        return entity;
    }

    // A walking character, bound to its mover as the physics step binds one.
    EntityId Character(const Vec3d& centre)
    {
        const EntityId entity = Living(centre);
        WorldState.AddComponent<CharacterController>(entity, CharacterController{ .Radius = 0.4f, .Height = 1.8f });
        Movers.Reconcile(WorldState, Logic);
        return entity;
    }

    void Tag(EntityId entity, GameplayTagId tag)
    {
        if (!WorldState.HasComponent<GameplayTagContainer>(entity))
            WorldState.AddComponent<GameplayTagContainer>(entity, GameplayTagContainer{});
        (void)WorldState.TryGet<GameplayTagContainer>(entity)->Grant(tag);
    }

    EntityId Launch(Vec3d direction = Vec3d(1.0f, 0.0f, 0.0f), float magnitude = 0.0f,
                    ProjectileLaunchResult* result = nullptr)
    {
        return System->Launch(ProjectileLaunch{ .Prefab = Prefab,
                                                .Instigator = Shooter,
                                                .Origin = Vec3d::Zero(),
                                                .Direction = direction,
                                                .Tick = TickIndex + 1,
                                                .Magnitude = magnitude },
                              result);
    }

    void Tick()
    {
        ++TickIndex;
        FixedLogicContext fixed{
            .Config = Config,
            .Runtime = Runtime,
            .Time = FixedSimTime{ .DeltaSeconds = kDt, .TickIndex = TickIndex },
            .Entities = WorldState,
            .Partitions = Logic,
        };
        Schedule.RunFixedLogic(fixed);
    }

    void Ticks(int count)
    {
        for (int i = 0; i < count; ++i)
            Tick();
    }

    Vec3d Position(EntityId entity) { return WorldState.TryGet<LocalTransform>(entity)->Value.Position; }
    float HealthOf(EntityId entity) { return WorldState.TryGet<AttributeSet>(entity)->GetBase(Health); }
    const ProjectileFlight& Flight(EntityId entity) { return *WorldState.TryGet<ProjectileFlight>(entity); }
    bool Flying(EntityId entity) { return WorldState.HasComponent<ProjectileMotion>(entity); }
    bool Drawn(EntityId entity) { return WorldState.TryGet<StaticMeshComponent>(entity)->Visible; }
    bool Emitting(EntityId entity) { return WorldState.TryGet<ParticleEmitterComponent>(entity)->Active; }

    std::size_t Cues(GameplayTagId cue)
    {
        const AbilityCueLog& log = *WorldState.TryGet<AbilityCueLog>(Shooter);
        std::size_t count = 0;
        for (const AbilityCueEntry& entry : log.Entries)
            count += entry.Seq != 0 && entry.Cue == cue ? 1u : 0u;
        return count;
    }

    static AuthoredValue EffectNamed(std::string path)
    {
        return AuthoredValue::DataAsset(AssetRef{ .Type = AssetType::Data, .Path = std::move(path) });
    }

    // strike.trace from the shooter along its aim, which is forward (-Z).
    VerbAdmission Trace(float range = 10.0f, std::string_view scaleQuery = {},
                        std::string effect = "asset://effects/damage.sdata", std::optional<Vec3d> along = {})
    {
        AuthoredArguments arguments(11);
        if (along)
            arguments.Set(8, AuthoredValue::Vector({ { along->X, along->Y, along->Z }, 3 }));
        arguments.Set(0, AuthoredValue::Entity(Shooter));
        arguments.Set(1, EffectNamed(std::move(effect)));
        arguments.Set(2, AuthoredValue::Float(range));
        arguments.Set(3, AuthoredValue::Float(0.0));
        arguments.Set(4, AuthoredValue::Tag(Charged));
        arguments.Set(5, AuthoredValue::Tag(Shot));
        arguments.Set(6, AuthoredValue::Tag(Impact));
        if (!scaleQuery.empty())
            arguments.Set(7, AuthoredValue::String(std::string(scaleQuery)));
        VerbInvocation call;
        call.Arguments = &arguments;
        call.Tick = TickIndex + 1;
        return CallGeneratedVerb(*Striker, AuthoredApiDefinition<StrikeOperations>::Name_Trace, call, &WorldState).Status;
    }

    // strike.area of burn at `point`.
    VerbAdmission Area(const Vec3d& point, float radius, bool strikesInstigator = false, float scale = 1.0f)
    {
        AuthoredArguments arguments(11);
        arguments.Set(0, AuthoredValue::Entity(Shooter));
        arguments.Set(1, AuthoredValue::Vector({ { point.X, point.Y, point.Z }, 3 }));
        arguments.Set(2, AuthoredValue::Float(radius));
        arguments.Set(3, EffectNamed("asset://effects/burn.sdata"));
        arguments.Set(5, AuthoredValue::Float(scale));
        arguments.Set(6, AuthoredValue::Bool(true));
        arguments.Set(7, AuthoredValue::Bool(strikesInstigator));
        arguments.Set(8, AuthoredValue::Tag(Impact));
        VerbInvocation call;
        call.Arguments = &arguments;
        call.Tick = TickIndex + 1;
        return CallGeneratedVerb(*Striker, AuthoredApiDefinition<StrikeOperations>::Name_Area, call, &WorldState).Status;
    }

    const AbilityCueEntry* LastCue(GameplayTagId cue)
    {
        const AbilityCueLog& log = *WorldState.TryGet<AbilityCueLog>(Shooter);
        const AbilityCueEntry* last = nullptr;
        for (const AbilityCueEntry& entry : log.Entries)
            if (entry.Seq != 0 && entry.Cue == cue && (last == nullptr || entry.Seq > last->Seq))
                last = &entry;
        return last;
    }

    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    ConsoleRegistry Console;
    LoggingProvider Logging;
    World WorldState;
    StoragePartitionSet Logic;
    EngineSchedule Schedule;
    FixedSimulationLoop Loop{ kDt };
    PhysicsWorld Physics;
    CharacterMoverPool Movers{ Physics };
    StubPrefabSpawner Prefabs;
    NetTickEstimator Clock;
    ReplicationInterpolation Interpolation;
    GameplayTagRegistry* Tags = nullptr;
    AttributeRegistry* Attributes = nullptr;
    EffectRegistry* Effects = nullptr;
    AttributeId Health;
    GameplayTagId Penetrable;
    GameplayTagId Charged;
    GameplayTagId Impact;
    GameplayTagId Shot;
    VerbRegistry* Verbs = nullptr;
    std::unique_ptr<VerbDispatcher> Dispatcher;
    std::unique_ptr<AuthoredEventDispatcher> Events;
    std::unique_ptr<AuthoredQueryDispatcher> Queries;
    std::vector<Recorded> Calls;
    std::unique_ptr<RecordingOperation> Record;
    std::vector<VerbBindingToken> Tokens;
    std::vector<AuthoredQueryBindingToken> QueryTokens;
    GameplayTagId Head;
    // projectile.launch from the Shooter's aim, scattering over `spread` degrees.
    [[nodiscard]] AuthoredArguments LaunchArguments(AssetRef prefab, double spread = 0.0) const
    {
        AuthoredArguments arguments(11);
        arguments.Set(0, AuthoredValue::Entity(Shooter));
        arguments.Set(1, AuthoredValue::Asset(std::move(prefab)));
        arguments.Set(4, AuthoredValue::Float(spread));
        arguments.Set(5, AuthoredValue::Float(1.0));
        arguments.Set(6, AuthoredValue::Float(0.0));
        arguments.Set(7, AuthoredValue::Float(1.0));
        arguments.Set(9, AuthoredValue::Float(0.0));
        arguments.Set(10, AuthoredValue::Float(0.0));
        return arguments;
    }

    ResponsesSystem* Responses = nullptr;
    ProjectileSystem* System = nullptr;
    std::optional<ProjectileOperations> Launcher;
    std::optional<StrikeOperations> Striker;
    AuthoredApiBindings Launched;
    EntityId Shooter;
    AssetId Prefab;
    std::uint64_t Shapes = 0;
    std::uint64_t TickIndex = 0;
    // Whether the next Bolt places a particle emitter on its root.
    bool Trailed = false;
};
} // namespace

TEST_F(ProjectileFixture, AProjectileFliesAtItsSpeedFromTheTickItIsLaunchedAndEndsWhenItsTimeIsUp)
{
    Bolt([](Projectile& p) { p.Lifetime = 0.35f; });
    const EntityId bolt = Launch();
    ASSERT_TRUE(bolt.IsValid());
    EXPECT_TRUE(WorldState.HasComponent<NetReplicated>(bolt)) << "every machine is to draw it";
    EXPECT_EQ(WorldState.TryGet<NetSpawnPrefab>(bolt)->Scene, Prefab);
    EXPECT_TRUE(WorldState.HasComponent<WorldTransformHistory>(bolt)) << "drawn between ticks";
    EXPECT_EQ(ProjectilesInFlight(WorldState), 1u);

    Tick();
    EXPECT_NEAR(Position(bolt).X, 1.0f, 1e-4f) << "it flew on the tick it was launched";
    EXPECT_EQ(Flight(bolt).LaunchTick, 1u);
    Ticks(2);
    EXPECT_NEAR(Position(bolt).X, 3.0f, 1e-4f);
    EXPECT_TRUE(Flying(bolt));
    Tick();
    EXPECT_NEAR(Position(bolt).X, 3.5f, 1e-4f) << "the last tick flies only the time it had left";
    EXPECT_FALSE(Flying(bolt));
    EXPECT_EQ(Flight(bolt).EndTick, 4u);
    EXPECT_FALSE(Drawn(bolt)) << "an ended projectile is hidden";
    EXPECT_EQ(ProjectilesInFlight(WorldState), 0u) << "an ended projectile gives its place back";
    EXPECT_EQ(Cues(Impact), 1u) << "where it ended is cued, struck or not";

    System->SetLingerTicks(2);
    Ticks(1);
    EXPECT_TRUE(WorldState.IsAlive(bolt)) << "kept long enough for its end to reach every peer";
    Ticks(1);
    EXPECT_FALSE(WorldState.IsAlive(bolt));
}

TEST_F(ProjectileFixture, AProjectileWithGravityFallsAlongAnArc)
{
    Bolt([](Projectile& p) { p.GravityScale = 1.0f; });
    const EntityId bolt = Launch();
    Ticks(10);
    EXPECT_NEAR(Position(bolt).X, 10.0f, 1e-3f);
    // One second of fall from rest: half of g, to a tick's integration.
    EXPECT_NEAR(Position(bolt).Y, -0.5f * 9.81f, 0.01f);
    const Quatf facing = WorldState.TryGet<LocalTransform>(bolt)->Value.Rotation;
    EXPECT_LT(facing.RotateVector(Vec3d::Forward()).Y, -0.5f) << "it faces the way it is falling";
}

TEST_F(ProjectileFixture, AProjectileFallsByItsWorldsGravityNotThePhysicsWorlds)
{
    WorldState.SetResource(WorldGravity{ .Strength = 3.0f });
    Bolt([](Projectile& p) { p.GravityScale = 1.0f; });
    const EntityId bolt = Launch();
    Ticks(10);
    EXPECT_NEAR(Position(bolt).Y, -0.5f * 3.0f, 0.01f);
}

TEST_F(ProjectileFixture, ItStrikesWhatItMeetsOnceAppliesItsEffectsAndStops)
{
    const EntityId wall = Box(Vec3d(3.0f, 0.0f, 0.0f), Vec3d(0.5f, 2.0f, 2.0f));
    const EntityId behind = Box(Vec3d(6.0f, 0.0f, 0.0f), Vec3d(0.5f, 2.0f, 2.0f));
    Bolt([](Projectile& p) { p.ScaledEffect = "asset://effects/boost.sdata"; });
    const EntityId bolt = Launch(Vec3d(1.0f, 0.0f, 0.0f), 2.0f);
    Ticks(5);

    EXPECT_FALSE(Flying(bolt));
    EXPECT_NEAR(Position(bolt).X, 2.4f, 0.02f) << "it stopped where its sphere met the wall";
    EXPECT_FLOAT_EQ(HealthOf(wall), 100.0f - 10.0f - 5.0f * 2.0f) << "its hit effect and its scaled effect";
    EXPECT_FLOAT_EQ(HealthOf(behind), 100.0f);
    EXPECT_EQ(Cues(Impact), 1u);
    EXPECT_EQ(System->Strikes(), 1u);
}

TEST_F(ProjectileFixture, ItNeverStrikesItsInstigator)
{
    BodyDesc body;
    body.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f));
    body.Position = Vec3d(1.0f, 0.0f, 0.0f);
    body.Motion = BodyMotion::Static;
    body.Layer = CollisionLayer::Static;
    body.UserData = PackEntity(Shooter);
    (void)Physics.AddBody(body);
    const EntityId bolt = Launch();
    Ticks(3);
    EXPECT_TRUE(Flying(bolt));
    EXPECT_GT(Position(bolt).X, 2.5f);
}

TEST_F(ProjectileFixture, ItStrikesAWalkingCharacter)
{
    const EntityId walker = Character(Vec3d(4.0f, 0.0f, 0.0f));
    const EntityId bolt = Launch();
    Ticks(6);
    EXPECT_FALSE(Flying(bolt));
    EXPECT_NEAR(Position(bolt).X, 4.0f - 0.4f - 0.1f, 0.02f) << "met at the capsule's surface";
    EXPECT_FLOAT_EQ(HealthOf(walker), 90.0f);
}

TEST_F(ProjectileFixture, ItPassesThroughWhatItsTagLetsItWhileItsHitsLast)
{
    Bolt([this](Projectile& p) {
        p.PassesThrough = Penetrable;
        p.MaxHits = 2;
    });
    const EntityId first = Box(Vec3d(2.0f, 0.0f, 0.0f), Vec3d(0.2f, 1.0f, 1.0f));
    const EntityId second = Box(Vec3d(4.0f, 0.0f, 0.0f), Vec3d(0.2f, 1.0f, 1.0f));
    const EntityId third = Box(Vec3d(6.0f, 0.0f, 0.0f), Vec3d(0.2f, 1.0f, 1.0f));
    for (const EntityId target : { first, second, third })
        Tag(target, Penetrable);
    const EntityId bolt = Launch();
    Ticks(8);
    EXPECT_FLOAT_EQ(HealthOf(first), 90.0f);
    EXPECT_FLOAT_EQ(HealthOf(second), 90.0f);
    EXPECT_FLOAT_EQ(HealthOf(third), 100.0f) << "its second hit was its last";
    EXPECT_FALSE(Flying(bolt));
    EXPECT_NEAR(Position(bolt).X, 3.7f, 0.02f);
}

TEST_F(ProjectileFixture, AnythingWithoutThePassThroughTagStopsIt)
{
    Bolt([this](Projectile& p) {
        p.PassesThrough = Penetrable;
        p.MaxHits = 4;
    });
    const EntityId wall = Box(Vec3d(2.0f, 0.0f, 0.0f), Vec3d(0.2f, 1.0f, 1.0f));
    const EntityId beyond = Box(Vec3d(4.0f, 0.0f, 0.0f), Vec3d(0.2f, 1.0f, 1.0f));
    Tag(beyond, Penetrable);
    const EntityId bolt = Launch();
    Ticks(6);
    EXPECT_FLOAT_EQ(HealthOf(wall), 90.0f);
    EXPECT_FLOAT_EQ(HealthOf(beyond), 100.0f);
    EXPECT_FALSE(Flying(bolt));
}

TEST_F(ProjectileFixture, AFrontWidensAsItFliesAndStrikesEachThingInItsArcOnce)
{
    Bolt([](Projectile& p) { p.FrontHalfAngle = 45.0f; p.MaxHits = 16; });
    const EntityId ahead = Character(Vec3d(4.5f, 0.0f, 0.0f));
    const EntityId aside = Character(Vec3d(4.0f, 0.0f, 3.0f));
    const EntityId beyondItsArc = Character(Vec3d(0.5f, 0.0f, -5.0f));
    const EntityId front = Launch();
    Ticks(3);
    EXPECT_NEAR(WorldState.TryGet<LocalTransform>(front)->Value.Scale.X, 3.0f / 20.0f, 1e-4f)
        << "three of the twenty metres it reaches in its lifetime";
    EXPECT_FLOAT_EQ(HealthOf(ahead), 100.0f);
    Ticks(5);
    EXPECT_FLOAT_EQ(HealthOf(ahead), 90.0f);
    EXPECT_FLOAT_EQ(HealthOf(aside), 90.0f);
    EXPECT_FLOAT_EQ(HealthOf(beyondItsArc), 100.0f);
    EXPECT_EQ(Cues(Impact), 2u);
    EXPECT_TRUE(Flying(front)) << "what it did not meet goes on";
}

TEST_F(ProjectileFixture, WhatStopsPartOfAFrontShieldsWhatIsBehindItAndNothingElse)
{
    Bolt([](Projectile& p) { p.FrontHalfAngle = 45.0f; p.MaxHits = 16; });
    (void)Box(Vec3d(2.0f, 0.0f, 0.0f), Vec3d(0.2f, 1.0f, 1.0f), false);
    const EntityId behind = Character(Vec3d(6.0f, 0.0f, 0.0f));
    const EntityId clear = Character(Vec3d(4.0f, 0.0f, 3.8f));
    const EntityId front = Launch();
    Ticks(9);
    EXPECT_FLOAT_EQ(HealthOf(behind), 100.0f) << "even the middle of it is stopped";
    EXPECT_FLOAT_EQ(HealthOf(clear), 90.0f);
    EXPECT_TRUE(Flying(front));
}

TEST_F(ProjectileFixture, AFrontEndsOnceAllOfItIsStoppedOrItHasStruckItsMost)
{
    Bolt([](Projectile& p) { p.FrontHalfAngle = 30.0f; p.MaxHits = 16; });
    (void)Box(Vec3d(3.0f, 0.0f, 0.0f), Vec3d(0.2f, 5.0f, 8.0f), false);
    const EntityId stopped = Launch();
    Ticks(6);
    EXPECT_FALSE(Flying(stopped));

    Bolt([](Projectile& p) { p.FrontHalfAngle = 30.0f; p.MaxHits = 1; });
    const EntityId near = Character(Vec3d(1.5f, 0.0f, 0.0f));
    const EntityId spent = Launch();
    Ticks(2);
    EXPECT_FLOAT_EQ(HealthOf(near), 90.0f);
    EXPECT_FALSE(Flying(spent));
}

TEST_F(ProjectileFixture, AFrontIsLevelWhicheverWayItIsAimed)
{
    Bolt([](Projectile& p) { p.FrontHalfAngle = 45.0f; });
    for (const Vec3d& aim : { Vec3d(1.0f, 0.5f, 0.0f), Vec3d(0.1f, 0.1f, 1.0f), Vec3d(-0.1f, 0.1f, -1.0f),
                              Vec3d(-1.0f, -0.7f, 0.4f) })
    {
        const EntityId front = Launch(aim);
        Ticks(2);
        const Quatf facing = WorldState.TryGet<LocalTransform>(front)->Value.Rotation;
        EXPECT_NEAR(facing.RotateVector(Vec3d(1.0f, 0.0f, 0.0f)).Y, 0.0f, 1e-3f)
            << aim.X << ", " << aim.Y << ", " << aim.Z;
        EXPECT_NEAR(facing.RotateVector(Vec3d::Forward()).Dot(aim.Normalized()), 1.0f, 1e-4f);
    }
}

TEST_F(ProjectileFixture, AFrontThatPassesThroughWhatItStrikesStopsAtItsMost)
{
    Bolt([this](Projectile& p) {
        p.FrontHalfAngle = 5.0f;
        p.PassesThrough = Penetrable;
        p.MaxHits = 2;
        p.Speed = 60.0f;
    });
    std::vector<EntityId> row;
    for (int i = 0; i < 4; ++i)
        Tag(row.emplace_back(Box(Vec3d(1.0f + static_cast<float>(i), 0.0f, 0.0f), Vec3d(0.1f, 1.0f, 1.0f))), Penetrable);
    const EntityId front = Launch();
    Ticks(2);
    EXPECT_FALSE(Flying(front));
    EXPECT_EQ(std::ranges::count_if(row, [this](EntityId struck) { return HealthOf(struck) < 100.0f; }), 2);
}

TEST_F(ProjectileFixture, AFrontsSplashIsWhereItWasStopped)
{
    Bolt([](Projectile& p) {
        p.FrontHalfAngle = 5.0f;
        p.Speed = 60.0f;
        p.SplashRadius = 1.5f;
        p.SplashEffect = "asset://effects/burn.sdata";
        p.SplashNeedsSight = true;
    });
    (void)Box(Vec3d(3.0f, 0.0f, 0.0f), Vec3d(0.2f, 5.0f, 8.0f), false);
    const EntityId before = Box(Vec3d(2.0f, 0.0f, 1.0f), Vec3d(0.2f, 0.2f, 0.2f));
    const EntityId front = Launch();
    Ticks(1);
    EXPECT_FALSE(Flying(front));
    EXPECT_FLOAT_EQ(HealthOf(before), 97.0f);
    EXPECT_NEAR(Position(front).X, 2.8f, 0.2f) << "not on past the wall";
}

TEST_F(ProjectileFixture, AFrontWhoseMiddleWasStoppedSplashesNothingBehindWhatStoppedIt)
{
    Bolt([](Projectile& p) {
        p.FrontHalfAngle = 60.0f;
        p.Lifetime = 0.5f;
        p.SplashRadius = 1.5f;
        p.SplashEffect = "asset://effects/burn.sdata";
        p.SplashOnExpire = true;
    });
    (void)Box(Vec3d(2.0f, 0.0f, 0.0f), Vec3d(0.2f, 1.0f, 1.0f), false);
    const EntityId behind = Box(Vec3d(5.0f, 0.0f, 0.0f), Vec3d(0.2f, 0.2f, 0.2f));
    const EntityId front = Launch();
    Ticks(8);
    EXPECT_FALSE(Flying(front));
    EXPECT_FLOAT_EQ(HealthOf(behind), 100.0f);
}

TEST_F(ProjectileFixture, AFrontIsSmallFromTheMomentItIsLaunched)
{
    Bolt([](Projectile& p) { p.FrontHalfAngle = 45.0f; });
    EXPECT_LT(WorldState.TryGet<LocalTransform>(Launch())->Value.Scale.X, 0.01f);
}

TEST_F(ProjectileFixture, AFrontFliesStraightOrIsNotLaunched)
{
    ProjectileLaunchResult result{};
    Bolt([](Projectile& p) { p.FrontHalfAngle = 30.0f; p.GravityScale = 1.0f; });
    EXPECT_FALSE(Launch(Vec3d(1.0f, 0.0f, 0.0f), 0.0f, &result).IsValid());
    EXPECT_EQ(result, ProjectileLaunchResult::Unresolved);
}

TEST_F(ProjectileFixture, ASplashReachesWhatItCanSeeButNeitherItsInstigatorNorWhatItStruck)
{
    Bolt([](Projectile& p) {
        p.SplashRadius = 3.0f;
        p.SplashEffect = "asset://effects/burn.sdata";
    });
    const EntityId wall = Box(Vec3d(3.0f, 0.0f, 0.0f), Vec3d(0.5f, 2.0f, 2.0f));
    const EntityId near = Character(Vec3d(2.0f, 0.0f, 1.5f));
    const EntityId hidden = Box(Vec3d(4.5f, 0.0f, 0.0f), Vec3d(0.3f, 0.3f, 0.3f));
    WorldState.TryGet<LocalTransform>(Shooter)->Value.Position = Vec3d(1.0f, 0.0f, 0.0f);
    WorldState.TryGet<WorldTransform>(Shooter)->Value.Position = Vec3d(1.0f, 0.0f, 0.0f);
    // A capsule well inside the splash, launching from inside itself.
    WorldState.AddComponent<CharacterController>(Shooter, CharacterController{ .Radius = 0.4f, .Height = 1.8f });
    WorldState.AddComponent<AttributeSet>(Shooter, AttributeSet{});
    (void)WorldState.TryGet<AttributeSet>(Shooter)->Add(Health, 100.0f);
    Movers.Reconcile(WorldState, Logic);
    (void)Launch();
    Ticks(5);
    EXPECT_FLOAT_EQ(HealthOf(wall), 90.0f) << "struck once, and not splashed as well";
    EXPECT_FLOAT_EQ(HealthOf(near), 97.0f) << "within the splash and in sight";
    EXPECT_FLOAT_EQ(HealthOf(hidden), 100.0f) << "behind the wall";
    EXPECT_FLOAT_EQ(HealthOf(Shooter), 100.0f);
}

TEST_F(ProjectileFixture, ASplashIsAShotToWhatItReachesAndToWhatIsInItsWay)
{
    Bolt([](Projectile& p) {
        p.SplashRadius = 3.0f;
        p.SplashEffect = "asset://effects/burn.sdata";
    });
    constexpr CollisionFilter kNoShots{ .Is = CollisionChannels::World,
                                        .Meets = CollisionChannels::All & ~CollisionChannels::Shot };
    (void)Box(Vec3d(3.0f, 0.0f, 0.0f), Vec3d(0.5f, 2.0f, 2.0f));
    const EntityId passed = Box(Vec3d(2.0f, 0.0f, 0.9f), Vec3d(0.5f, 0.5f, 0.2f), true, kNoShots);
    const EntityId beyond = Box(Vec3d(2.0f, 0.0f, 2.0f), Vec3d(0.3f, 0.3f, 0.3f));
    (void)Launch();
    Ticks(5);
    EXPECT_FLOAT_EQ(HealthOf(passed), 100.0f) << "it does not meet shots";
    EXPECT_FLOAT_EQ(HealthOf(beyond), 97.0f) << "what does not meet shots hid it";
}

TEST_F(ProjectileFixture, AFusedProjectileSplashesWhereItsTimeRunsOut)
{
    Bolt([](Projectile& p) {
        p.Lifetime = 0.3f;
        p.SplashRadius = 1.0f;
        p.SplashOnExpire = true;
    });
    const EntityId walker = Character(Vec3d(3.0f, 0.0f, 1.2f));
    (void)Launch();
    Ticks(3);
    EXPECT_FLOAT_EQ(HealthOf(walker), 90.0f) << "the hit effect, as the splash names none";
}

TEST_F(ProjectileFixture, WhatItStrikesHearsProjectileHitWithItsKind)
{
    const EntityId wall = Box(Vec3d(3.0f, 0.0f, 0.0f), Vec3d(0.5f, 2.0f, 2.0f), false);
    WorldState.AddComponent<::Responses>(wall, ::Responses{});
    const std::optional<JsonValue> bindings = JsonParse(R"({"struck": {"on": "projectile.hit", "sequence": {
        "conditions": [{"tag": "kind", "tags": {"any": ["Test.Shot.Charged"]}}],
        "commands": [{"verb": "test.record", "arguments": {"target": {"port": "instigator"}}}]}}})");
    ASSERT_TRUE(bindings.has_value());
    ASSERT_TRUE(SetResponseBindings(WorldState, wall, *bindings));
    (void)Launch();
    Ticks(6);
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls.front().Target, Shooter);
}

// By the body it met: a dropped prop of an entity that says nothing of moving is no wall.
TEST_F(ProjectileFixture, ItStopsAgainstTheLevelOnlyWhereWhatItMetNeverMovesNorIsHurt)
{
    const Vec3d half(0.5f, 0.5f, 0.5f);
    (void)Box(Vec3d(3.0f, 0.0f, 0.0f), half, false);
    (void)Box(Vec3d(0.0f, 0.0f, 3.0f), half, true);
    BodyDesc limp;
    limp.Shape = CollisionShape::MakeBox(half);
    limp.Position = Vec3d(-3.0f, 0.0f, 0.0f);
    limp.Motion = BodyMotion::Dynamic;
    limp.UserData = PackEntity(WorldState.CreateEntity());
    (void)Physics.AddBody(limp);

    for (const float radius : { 0.1f, 0.0f })
    {
        SCOPED_TRACE(radius);
        Bolt([radius](Projectile& p) { p.Radius = radius; });
        const auto stopTowards = [this](const Vec3d& direction) {
            const EntityId bolt = Launch(direction);
            for (int tick = 0; tick < 6; ++tick)
            {
                Tick();
                if (const ProjectileStop* const stop = WorldState.GetResource<ProjectileStops>().Find(bolt))
                    return std::optional(stop->Kind);
            }
            return std::optional<ProjectileStopKind>{};
        };
        EXPECT_EQ(stopTowards(Vec3d(1.0f, 0.0f, 0.0f)), ProjectileStopKind::Level);
        EXPECT_EQ(stopTowards(Vec3d(0.0f, 0.0f, 1.0f)), ProjectileStopKind::Struck) << "it can be hurt";
        EXPECT_EQ(stopTowards(Vec3d(-1.0f, 0.0f, 0.0f)), ProjectileStopKind::Struck) << "it moves";
    }
}

TEST_F(ProjectileFixture, AStrikeNamesWhatItsTargetIsMadeOf)
{
    const GameplayTagId metal = *Tags->RegisterTag("Test.Surface.Metal");
    const EntityId wall = Box(Vec3d(3.0f, 0.0f, 0.0f), Vec3d(0.5f, 2.0f, 2.0f), false, kWorldCollision, metal);
    WorldState.AddComponent<::Responses>(wall, ::Responses{});
    const std::optional<JsonValue> bindings = JsonParse(R"({"struck": {"on": "projectile.hit", "sequence": {
        "conditions": [{"tag": "surface", "tags": {"any": ["Test.Surface.Metal"]}}],
        "commands": [{"verb": "test.record", "arguments": {"target": {"port": "instigator"}}}]}}})");
    ASSERT_TRUE(bindings.has_value());
    ASSERT_TRUE(SetResponseBindings(WorldState, wall, *bindings));
    (void)Launch();
    Ticks(6);
    EXPECT_EQ(Calls.size(), 1u) << "swept as a ball";
    Bolt([](Projectile& p) { p.Radius = 0.0f; });
    (void)Launch();
    Ticks(6);
    EXPECT_EQ(Calls.size(), 2u) << "cast as a ray";
}

TEST_F(ProjectileFixture, AStrikeNamesTheRegionItLandsOnAndScalesItsEffectsByTheGamesQuery)
{
    Bolt([](Projectile& p) { p.HitScaleQuery = "test.region_scale"; });
    const EntityId high = Box(Vec3d(3.0f, 0.0f, 0.0f), Vec3d(0.5f, 2.0f, 2.0f));
    HeadOf(high, Vec3d(3.0f, 0.0f, 0.0f), 0.6f);
    WorldState.AddComponent<::Responses>(high, ::Responses{});
    const std::optional<JsonValue> bindings = JsonParse(R"({"struck": {"on": "projectile.hit", "sequence": {
        "conditions": [{"tag": "region", "tags": {"any": ["Test.Region.Head"]}}],
        "commands": [{"verb": "test.record", "arguments": {"target": {"port": "instigator"}}}]}}})");
    ASSERT_TRUE(bindings.has_value());
    ASSERT_TRUE(SetResponseBindings(WorldState, high, *bindings));
    (void)Launch();
    Ticks(6);
    EXPECT_FLOAT_EQ(HealthOf(high), 80.0f) << "twice the hit effect on the head";
    ASSERT_EQ(Calls.size(), 1u) << "the delivery names the region";

    const EntityId low = Box(Vec3d(3.0f, 0.0f, 5.0f), Vec3d(0.5f, 2.0f, 2.0f));
    HeadOf(low, Vec3d(3.0f, 1.5f, 5.0f), 0.3f);
    (void)Launch(Vec3d(3.0f, 0.0f, 5.0f).Normalized());
    Ticks(8);
    EXPECT_FLOAT_EQ(HealthOf(low), 90.0f) << "a strike that misses the head applies as authored";
}

TEST_F(ProjectileFixture, APartOfABodyThatIsStruckSaysTheRegionAndNoPlacedOneIsAsked)
{
    const GameplayTagId torso = *Tags->RegisterTag("Test.Region.Torso");
    const std::pair<Vec3d, GameplayTagId> ways[] = { { Vec3d(1.0f, 0.0f, 0.0f), Head }, { Vec3d(0.0f, 0.0f, 1.0f), torso } };
    for (const float radius : { 0.0f, 0.1f })
    {
        Bolt([radius](Projectile& p) { p.Radius = radius; p.HitScaleQuery = "test.region_scale"; });
        for (const auto& [way, region] : ways)
        {
            SCOPED_TRACE(std::format("radius {}, region {}", radius, Tags->GetName(region)));
            const Vec3d at = way * (radius > 0.0f ? -4.0f : 4.0f);
            const EntityId target = Living(at);
            HeadOf(target, at, 0.6f);
            const BodyPart part{ .Shape = CollisionShape::MakeSphere(0.3f), .Region = region };
            ASSERT_TRUE(Physics.AddBodyOfParts({ .Parts = { &part, 1 }, .Position = at, .UserData = PackEntity(target) })
                            .IsValid());
            (void)Launch(at.Normalized());
            Ticks(8);
            EXPECT_FLOAT_EQ(HealthOf(target), region == Head ? 80.0f : 90.0f);
        }
    }
}

TEST_F(ProjectileFixture, ALaunchPastCapacityIsRefusedUntilOneEnds)
{
    Bolt([](Projectile& p) { p.Lifetime = 0.1f; });
    System->SetCapacity(2);
    ProjectileLaunchResult result{};
    (void)Launch(Vec3d(1.0f, 0.0f, 0.0f), 0.0f, &result);
    (void)Launch(Vec3d(1.0f, 0.0f, 0.0f), 0.0f, &result);
    EXPECT_EQ(result, ProjectileLaunchResult::Launched);
    EXPECT_FALSE(Launch(Vec3d(1.0f, 0.0f, 0.0f), 0.0f, &result).IsValid());
    EXPECT_EQ(result, ProjectileLaunchResult::Full);
    Tick();
    EXPECT_TRUE(Launch(Vec3d(1.0f, 0.0f, 0.0f), 0.0f, &result).IsValid()) << "an ended one is no longer in flight";
}

// The limit a launch is refused at is the World's, beside the count it is compared
// with, so whatever admits a launch before committing to it -- a phase's hold, ahead
// of the cost and the cooldown -- predicts every outcome exactly, however many
// instigators launch in the tick: each launch counts the moment it is made.
TEST_F(ProjectileFixture, CapacityIsTheWorldsSoAnAdmissionAheadOfALaunchAgreesWithIt)
{
    EXPECT_EQ(ProjectileCapacity(WorldState), kProjectileDefaultCapacity);
    System->SetCapacity(3);
    EXPECT_EQ(ProjectileCapacity(WorldState), 3u);
    EXPECT_EQ(System->GetCapacity(), 3u);

    const EntityId other = WorldState.CreateEntity();
    WorldState.AddComponent<LocalTransform>(other, LocalTransform{});
    WorldState.AddComponent<WorldTransform>(other, WorldTransform{});
    for (int shot = 0; shot < 5; ++shot)
    {
        const bool admitted = ProjectilesInFlight(WorldState) < ProjectileCapacity(WorldState);
        ProjectileLaunchResult result{};
        const EntityId launched = System->Launch(
            ProjectileLaunch{ .Prefab = Prefab, .Instigator = shot % 2 == 0 ? Shooter : other,
                              .Direction = Vec3d::Forward() },
            &result);
        EXPECT_EQ(launched.IsValid(), admitted) << "shot " << shot;
        EXPECT_EQ(result, admitted ? ProjectileLaunchResult::Launched : ProjectileLaunchResult::Full) << "shot " << shot;
    }
    EXPECT_EQ(ProjectilesInFlight(WorldState), 3u);
    const World empty;
    EXPECT_EQ(ProjectileCapacity(empty), kProjectileDefaultCapacity) << "a World with no projectile system";
}

TEST_F(ProjectileFixture, APrefabWithoutAProjectileOrWithAnUnknownEffectDoesNotLaunch)
{
    ProjectileLaunchResult result{};
    EXPECT_FALSE(System->Launch(ProjectileLaunch{ .Prefab = AssetId{ 0x404 }, .Direction = Vec3d::Forward() },
                                &result)
                     .IsValid());
    EXPECT_EQ(result, ProjectileLaunchResult::Unresolved);

    Bolt([](Projectile& p) { p.HitEffect = "asset://effects/nothing.sdata"; });
    EXPECT_FALSE(Launch(Vec3d(1.0f, 0.0f, 0.0f), 0.0f, &result).IsValid());
    EXPECT_EQ(result, ProjectileLaunchResult::Unresolved);
    EXPECT_EQ(ProjectilesInFlight(WorldState), 0u);
}

TEST_F(ProjectileFixture, ScatterIsChosenByTheSeedAloneAndStaysInsideItsCone)
{
    auto direction = [&](std::uint64_t seed) {
        const EntityId bolt = System->Launch(ProjectileLaunch{ .Prefab = Prefab,
                                                               .Instigator = Shooter,
                                                               .Direction = Vec3d(1.0f, 0.0f, 0.0f),
                                                               .SpreadDegrees = 5.0f,
                                                               .Seed = seed });
        return WorldState.TryGet<ProjectileMotion>(bolt)->Velocity.Normalized();
    };
    const Vec3d a = direction(7);
    const Vec3d b = direction(7);
    const Vec3d c = direction(8);
    EXPECT_NEAR((a - b).Magnitude(), 0.0f, 1e-6f);
    EXPECT_GT((a - c).Magnitude(), 1e-4f);
    for (const Vec3d& d : { a, c })
        EXPECT_GE(d.X, std::cos(5.0f * 3.14159265f / 180.0f) - 1e-5f);
}

TEST_F(ProjectileFixture, AnInstigatorsSeedIsItsOwnWhateverElseLaunchesThatTick)
{
    const EntityId other = WorldState.CreateEntity();
    (void)NextShotSeed(WorldState, other, 6);
    (void)NextShotSeed(WorldState, other, 6);
    const std::uint64_t first = NextShotSeed(WorldState, Shooter, 6);
    const std::uint64_t second = NextShotSeed(WorldState, Shooter, 6);
    EXPECT_NE(first, second) << "two launches in one tick scatter apart";

    // The same tick on a machine where nobody else fired.
    World alone;
    EXPECT_EQ(NextShotSeed(alone, Shooter, 6), first);
    EXPECT_EQ(NextShotSeed(alone, Shooter, 6), second);
    EXPECT_NE(NextShotSeed(alone, Shooter, 7), first) << "and the next tick's is its own";
}

// The prefab is a Scene asset argument. A binding compiled against the mounted
// assets names it by id, and the verb launches it by that id, resolving no path.
TEST_F(ProjectileFixture, TheLaunchVerbLaunchesTheCompiledPrefabByIdWithNoPathToResolve)
{
    AuthoredArguments arguments =
        LaunchArguments(AssetRef{ AssetType::Scene, "asset://prefabs/not/mounted.smap", Prefab });
    VerbInvocation call;
    call.Arguments = &arguments;
    EXPECT_EQ(CallGeneratedVerb(*Launcher, AuthoredApiDefinition<ProjectileOperations>::Name_Launch, call).Status, VerbAdmission::Accepted)
        << "this host has no asset system: the id alone names the prefab";
    EXPECT_EQ(ProjectilesInFlight(WorldState), 1u);

    arguments.Set(1, AuthoredValue::String("asset://prefabs/not/mounted.smap"));
    EXPECT_EQ(CallGeneratedVerb(*Launcher, AuthoredApiDefinition<ProjectileOperations>::Name_Launch, call).Status, VerbAdmission::InvalidArguments)
        << "a path string is not a prefab";
}

TEST_F(ProjectileFixture, AShotPlacedAcrossTheSpreadGoesThereHoweverItsLauncherLooks)
{
    WorldState.AddComponent<LookOrientation>(Shooter, LookOrientation{});
    AuthoredArguments arguments = LaunchArguments(AssetRef{ AssetType::Scene, "asset://prefabs/bolt.smap", Prefab }, 6.0);
    std::vector<EntityId> launched;
    const auto heading = [&](float across) {
        arguments.Set(8, AuthoredValue::Float(across));
        VerbInvocation call;
        call.Arguments = &arguments;
        EXPECT_EQ(CallGeneratedVerb(*Launcher, AuthoredApiDefinition<ProjectileOperations>::Name_Launch, call).Status,
                  VerbAdmission::Accepted);
        Vec3d found;
        const World& reader = WorldState;
        reader.ForEachComponent<ProjectileMotion>([&](EntityId shot, const ProjectileMotion& motion) {
            if (std::ranges::find(launched, shot) != launched.end())
                return;
            launched.push_back(shot);
            found = motion.Velocity.Normalized();
        });
        return found;
    };
    for (const float pitch : { 0.0f, 60.0f })
    {
        WorldState.TryGet<LookOrientation>(Shooter)->Pitch = ToRadians(pitch);
        const Vec3d aimed = AimOf(WorldState, Shooter).Direction;
        for (const float across : { -1.0f, 0.0f, 0.5f, 1.0f })
        {
            const Vec3d went = heading(across);
            EXPECT_NEAR(ToDegrees(std::acos(std::min(went.Dot(aimed), 1.0f))), std::abs(across) * 6.0f, 0.05f);
            EXPECT_NEAR(went.X, std::sin(ToRadians(across * 6.0f)), 1e-4f) << "its right is +X";
        }
    }
}

TEST_F(ProjectileFixture, AShotScattersOverItsOwnPartOfAFlatSpreadAndNeverPastIt)
{
    WorldState.AddComponent<LookOrientation>(Shooter, LookOrientation{});
    constexpr float kSpread = 10.0f;
    constexpr int kShots = 40;
    const AssetRef bolt{ AssetType::Scene, "asset://prefabs/bolt.smap", Prefab };
    for (int shot = 0; shot < kShots; ++shot)
    {
        VerbInvocation call;
        call.Tick = static_cast<std::uint64_t>(shot);
        ASSERT_EQ(Launcher->Launch(call, Shooter, bolt, {}, {}, kSpread, 1.0f, 0.0f, 0.0f, 0.7f, 0.5f, 0.1f),
                  VerbAdmission::Accepted);
    }
    float least = kSpread, most = -kSpread, highest = 0.0f;
    const World& reader = WorldState;
    reader.ForEachComponent<ProjectileMotion>([&](EntityId, const ProjectileMotion& motion) {
        const Vec3d way = motion.Velocity.Normalized();
        const float right = ToDegrees(std::atan2(way.X, -way.Z));
        least = std::min(least, right);
        most = std::max(most, right);
        highest = std::max(highest, std::abs(ToDegrees(std::asin(way.Y))));
    });
    EXPECT_GE(least, 0.2f * kSpread - 0.01f);
    EXPECT_LT(least, 0.35f * kSpread) << "it uses all of its part";
    EXPECT_LE(most, kSpread + 0.01f) << "stopped at the spread's edge";
    EXPECT_GT(most, 0.95f * kSpread);
    EXPECT_LE(highest, 0.1f * kSpread + 0.01f);
    EXPECT_GT(highest, 0.02f * kSpread);
}

TEST_F(ProjectileFixture, TheLaunchVerbRefusesWhatItCannotResolve)
{
    // Compiled with nothing to check against, so it names only its path.
    AuthoredArguments arguments = LaunchArguments(AssetRef{ AssetType::Scene, "asset://prefabs/missing.smap" });
    VerbInvocation call;
    call.Arguments = &arguments;
    EXPECT_EQ(CallGeneratedVerb(*Launcher, AuthoredApiDefinition<ProjectileOperations>::Name_Launch, call).Status, VerbAdmission::UnresolvedReference)
        << "a host with no asset system resolves no path";
    AuthoredArguments missing(1);
    missing.Set(0, AuthoredValue::Entity(Shooter));
    call.Arguments = &missing;
    EXPECT_EQ(CallGeneratedVerb(*Launcher, AuthoredApiDefinition<ProjectileOperations>::Name_Launch, call).Status, VerbAdmission::InvalidArguments);
}

TEST_F(ProjectileFixture, AMachineThatIsNotTheAuthorityNeverLaunchesFliesOrStrikes)
{
    const EntityId wall = Box(Vec3d(1.0f, 0.0f, 0.0f), Vec3d(0.5f, 2.0f, 2.0f));
    const EntityId bolt = Launch();
    WorldState.AddResource<SimulationAuthority>(SimulationAuthority{ .Authoritative = false });
    ProjectileLaunchResult result{};
    EXPECT_FALSE(Launch(Vec3d(1.0f, 0.0f, 0.0f), 0.0f, &result).IsValid());
    EXPECT_EQ(result, ProjectileLaunchResult::Refused);
    Ticks(4);
    EXPECT_NEAR(Position(bolt).X, 0.0f, 1e-6f) << "a mirrored projectile moves only as the authority says";
    EXPECT_FLOAT_EQ(HealthOf(wall), 100.0f);
}

TEST_F(ProjectileFixture, AMirroredProjectileIsDrawnOnlyWhileThePresentedTickIsInItsFlight)
{
    const EntityId bolt = Launch();
    WorldState.AddResource<SimulationAuthority>(SimulationAuthority{ .Authoritative = false });
    // The authority's ticks are this machine's, with no flight: presented ticks
    // run the interpolation lag behind.
    Clock.Observe(0, 0, 0, kDt);
    WorldState.TryGet<ProjectileFlight>(bolt)->LaunchTick = 10;
    const std::uint64_t lag = Interpolation.PresentationLagTicks();

    while (TickIndex + 1 < 10 + lag)
    {
        Tick();
        EXPECT_FALSE(Drawn(bolt)) << "not before it was launched, at tick " << TickIndex;
    }
    Tick();
    EXPECT_TRUE(Drawn(bolt)) << "from its launch";
    WorldState.TryGet<ProjectileFlight>(bolt)->EndTick = 14;
    while (TickIndex + 1 <= 14 + lag)
    {
        Tick();
        EXPECT_TRUE(Drawn(bolt)) << "through its end, at tick " << TickIndex;
    }
    Tick();
    EXPECT_FALSE(Drawn(bolt)) << "and not after";
}

TEST_F(ProjectileFixture, AMirroredProjectileAlreadyDueIsDrawnBetweenTicksFromItsFirst)
{
    const EntityId bolt = Launch();
    WorldState.AddResource<SimulationAuthority>(SimulationAuthority{ .Authoritative = false });
    Clock.Observe(0, 0, 0, kDt);
    while (TickIndex < 10 + Interpolation.PresentationLagTicks())
        Tick();
    // As it is when its prefab has just been built here.
    WorldState.RemoveComponent<WorldTransformHistory>(bolt);
    ProjectileFlight& flight = *WorldState.TryGet<ProjectileFlight>(bolt);
    flight = { .Instigator = flight.Instigator, .LaunchTick = 5 };
    ASSERT_TRUE(flight.Shown) << "so nothing about it changes when it is presented";
    Tick();
    EXPECT_TRUE(WorldState.HasComponent<WorldTransformHistory>(bolt)) << "its muzzle waits for this";
    EXPECT_TRUE(Drawn(bolt));
}

// The one fact that draws a projectile's meshes also drives the emitters its
// prefab places, so a trail never follows a projectile no one can see.
TEST_F(ProjectileFixture, AMirroredProjectilesEmittersEmitOnlyWhileItIsDrawn)
{
    Trailed = true;
    Bolt();
    const EntityId bolt = Launch();
    WorldState.AddResource<SimulationAuthority>(SimulationAuthority{ .Authoritative = false });
    Clock.Observe(0, 0, 0, kDt);
    WorldState.TryGet<ProjectileFlight>(bolt)->LaunchTick = 10;
    WorldState.TryGet<ProjectileFlight>(bolt)->EndTick = 14;
    const std::uint64_t lag = Interpolation.PresentationLagTicks();
    bool shown = false;
    while (TickIndex < 16 + lag)
    {
        Tick();
        EXPECT_EQ(Emitting(bolt), Drawn(bolt)) << "at tick " << TickIndex;
        shown = shown || Drawn(bolt);
    }
    EXPECT_TRUE(shown);
    EXPECT_FALSE(Emitting(bolt)) << "hidden after its end, so its trail stops";
}

TEST_F(ProjectileFixture, AnEndedProjectileStopsItsEmittersOnTheAuthority)
{
    Trailed = true;
    Bolt();
    const EntityId bolt = Launch();
    Tick();
    EXPECT_TRUE(Emitting(bolt)) << "in flight";
    System->Recall(bolt, TickIndex);
    EXPECT_FALSE(Drawn(bolt));
    EXPECT_FALSE(Emitting(bolt));
}

TEST_F(ProjectileFixture, ATraceStrikesTheFirstThingAlongTheAimAndItHearsProjectileHit)
{
    const EntityId near = Box(Vec3d(0.0f, 0.0f, -3.0f), Vec3d(0.5f, 0.5f, 0.5f));
    const EntityId far = Box(Vec3d(0.0f, 0.0f, -6.0f), Vec3d(0.5f, 0.5f, 0.5f));
    WorldState.AddComponent<::Responses>(near, ::Responses{});
    const std::optional<JsonValue> bindings = JsonParse(R"({"struck": {"on": "projectile.hit", "sequence": {
        "conditions": [{"tag": "kind", "tags": {"any": ["Test.Shot.Charged"]}}],
        "commands": [{"verb": "test.record", "arguments": {"target": {"port": "instigator"}}}]}}})");
    ASSERT_TRUE(bindings.has_value());
    ASSERT_TRUE(SetResponseBindings(WorldState, near, *bindings));
    EXPECT_EQ(Trace(), VerbAdmission::Accepted);
    EXPECT_FLOAT_EQ(HealthOf(near), 90.0f) << "struck at once, not on a later tick";
    EXPECT_FLOAT_EQ(HealthOf(far), 100.0f) << "behind what it struck";
    Tick();
    ASSERT_EQ(Calls.size(), 1u);
    EXPECT_EQ(Calls.front().Target, Shooter);
    ASSERT_NE(LastCue(Impact), nullptr);
    EXPECT_EQ(LastCue(Impact)->Target, near);
    EXPECT_NEAR(LastCue(Impact)->Point.Z, -2.5f, 1e-3f);
    ASSERT_NE(LastCue(Shot), nullptr);
    EXPECT_NEAR(LastCue(Shot)->Point.Z, -2.5f, 1e-3f) << "the ray ends where it struck";
    EXPECT_EQ(Striker->Struck(), 1u);
}

TEST_F(ProjectileFixture, ATraceGivenADirectionGoesThatWayInsteadOfTheAims)
{
    const EntityId aimedAt = Box(Vec3d(0.0f, 0.0f, -3.0f), Vec3d(0.5f, 0.5f, 0.5f));
    const EntityId given = Box(Vec3d(3.0f, 0.0f, 0.0f), Vec3d(0.5f, 0.5f, 0.5f));
    const std::string damage = "asset://effects/damage.sdata";
    ASSERT_EQ(Trace(10.0f, {}, damage, Vec3d(2.0f, 0.0f, 0.0f)), VerbAdmission::Accepted);
    EXPECT_FLOAT_EQ(HealthOf(aimedAt), 100.0f);
    EXPECT_FLOAT_EQ(HealthOf(given), 90.0f);
    EXPECT_EQ(Trace(10.0f, {}, damage, Vec3d::Zero()), VerbAdmission::InvalidArguments);
}

TEST_F(ProjectileFixture, ATraceThatMeetsNothingEndsAtItsRangeStrikingNothing)
{
    EXPECT_EQ(Trace(4.0f), VerbAdmission::Accepted);
    EXPECT_EQ(LastCue(Impact), nullptr);
    ASSERT_NE(LastCue(Shot), nullptr);
    EXPECT_NEAR(LastCue(Shot)->Point.Z, -4.0f, 1e-4f);
    EXPECT_NEAR(LastCue(Shot)->Normal.Z, -1.0f, 1e-4f) << "facing the way it went";
    EXPECT_EQ(Striker->Traces(), 1u);
    EXPECT_EQ(Striker->Struck(), 0u);
}

TEST_F(ProjectileFixture, ATraceNeverStrikesItsInstigatorEvenFromInsideItsBody)
{
    WorldState.AddComponent<CharacterController>(Shooter, CharacterController{ .Radius = 0.4f, .Height = 1.8f });
    WorldState.AddComponent<AttributeSet>(Shooter, AttributeSet{});
    (void)WorldState.TryGet<AttributeSet>(Shooter)->Add(Health, 100.0f);
    Movers.Reconcile(WorldState, Logic);
    const EntityId wall = Box(Vec3d(0.0f, 0.0f, -3.0f), Vec3d(0.5f, 0.5f, 0.5f));
    EXPECT_EQ(Trace(), VerbAdmission::Accepted);
    EXPECT_FLOAT_EQ(HealthOf(Shooter), 100.0f);
    EXPECT_FLOAT_EQ(HealthOf(wall), 90.0f);
}

TEST_F(ProjectileFixture, ATraceNamesTheRegionItStrikesAndScalesByTheGamesQuery)
{
    const EntityId target = Box(Vec3d(0.0f, 0.0f, -3.0f), Vec3d(0.5f, 2.0f, 0.5f));
    HeadOf(target, Vec3d(0.0f, 0.0f, -3.0f), 0.6f);
    EXPECT_EQ(Trace(10.0f, "test.region_scale"), VerbAdmission::Accepted);
    EXPECT_FLOAT_EQ(HealthOf(target), 80.0f) << "twice the effect on the head";
    EXPECT_EQ(Trace(10.0f, "test.no_such_query"), VerbAdmission::InvalidArguments);
    EXPECT_EQ(Trace(10.0f, {}, "asset://effects/missing.sdata"), VerbAdmission::InvalidArguments);
    EXPECT_FLOAT_EQ(HealthOf(target), 80.0f) << "neither refused trace struck";
}

TEST_F(ProjectileFixture, AnAreaReachesWhatItCanSeeScaledAndNotItsInstigatorUnlessAsked)
{
    WorldState.AddComponent<CharacterController>(Shooter, CharacterController{ .Radius = 0.4f, .Height = 1.8f });
    WorldState.AddComponent<AttributeSet>(Shooter, AttributeSet{});
    (void)WorldState.TryGet<AttributeSet>(Shooter)->Add(Health, 100.0f);
    Movers.Reconcile(WorldState, Logic);
    const EntityId wall = Box(Vec3d(2.0f, 0.0f, 0.0f), Vec3d(0.2f, 2.0f, 2.0f), false);
    const EntityId near = Character(Vec3d(1.0f, 0.0f, 1.5f));
    const EntityId hidden = Box(Vec3d(2.8f, 0.0f, 0.0f), Vec3d(0.3f, 0.3f, 0.3f));
    EXPECT_EQ(Area(Vec3d(0.5f, 0.0f, 0.0f), 3.0f, false, 2.0f), VerbAdmission::Accepted);
    EXPECT_FLOAT_EQ(HealthOf(near), 94.0f) << "within reach and in sight, at twice the burn";
    EXPECT_FLOAT_EQ(HealthOf(hidden), 100.0f) << "behind the wall";
    EXPECT_FLOAT_EQ(HealthOf(Shooter), 100.0f);
    (void)wall;
    ASSERT_NE(LastCue(Impact), nullptr);
    EXPECT_NEAR(LastCue(Impact)->Point.X, 0.5f, 1e-5f);

    EXPECT_EQ(Area(Vec3d(0.5f, 0.0f, 0.0f), 3.0f, true), VerbAdmission::Accepted);
    EXPECT_FLOAT_EQ(HealthOf(Shooter), 97.0f) << "asked to reach its instigator";
    EXPECT_EQ(Striker->Areas(), 2u);
    EXPECT_EQ(Striker->Reached(), 3u);
}

TEST_F(ProjectileFixture, PropsAnAreaReachesNeverTakeThePlacesOfWhatItCanChange)
{
    // A ring of props round the point, twice as many as an area strikes, with
    // three it can change among them: first, halfway and last.
    constexpr int kProps = 2 * static_cast<int>(kMostAreaStrikes);
    std::vector<EntityId> changed;
    for (int i = 0; i <= kProps + 2; ++i)
    {
        const float turn = 2.0f * 3.14159265f * static_cast<float>(i) / static_cast<float>(kProps + 3);
        const bool damageable = i == 0 || i == kProps / 2 || i == kProps + 2;
        const EntityId box = Box(Vec3d(2.0f * std::cos(turn), 0.0f, 2.0f * std::sin(turn)),
                                 Vec3d(0.02f, 0.02f, 0.02f), damageable);
        if (damageable)
            changed.push_back(box);
    }
    EXPECT_EQ(Area(Vec3d::Zero(), 3.0f), VerbAdmission::Accepted);
    for (const EntityId box : changed)
        EXPECT_FLOAT_EQ(HealthOf(box), 97.0f);
    EXPECT_EQ(Striker->Reached(), 3u);
    EXPECT_EQ(Striker->BeyondMost(), 0u) << "only what it could change counts past the most";
}

TEST_F(ProjectileFixture, AStrikeIsMadeOnTheAuthorityAlone)
{
    const EntityId wall = Box(Vec3d(0.0f, 0.0f, -3.0f), Vec3d(0.5f, 0.5f, 0.5f));
    WorldState.AddResource<SimulationAuthority>(SimulationAuthority{ .Authoritative = false });
    EXPECT_EQ(Trace(), VerbAdmission::NotAuthority);
    EXPECT_EQ(Area(Vec3d(0.0f, 0.0f, -2.0f), 3.0f), VerbAdmission::NotAuthority);
    EXPECT_FLOAT_EQ(HealthOf(wall), 100.0f);
}
