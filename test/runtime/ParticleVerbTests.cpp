// vfx.emit: the one way gameplay and presentation start particles. It only
// queues a spawn, answers Unavailable where nothing presents, and refuses what
// it cannot play rather than dropping what it accepted.

#include "GeneratedVerbCall.h"
#include "ParticleTestContent.h"

#include <app/EngineSchedule.h>
#include <app/EngineVocabulary.h>
#include <authored/AuthoredValue.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <core/assets/AssetStoreTable.h>
#include <core/console/ConsoleRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <particles/ParticleSystem.h>
#include <particles/ParticleVerbs.h>
#include <world/GravityFrame.h>

#include <gtest/gtest.h>

#include "../support/TurnedUps.h"

#include <limits>
#include <optional>

namespace
{
constexpr const char* kImpactPath = "asset://fx/impact.sdata";

AuthoredValue VectorValue(Vec3d value)
{
    return AuthoredValue::Vector({ .Components = { value.X, value.Y, value.Z, 0.0 }, .Length = 3 });
}

struct EmitCall
{
    AuthoredArguments Arguments{ 6 };
    VerbInvocation Invocation;

    EmitCall(const char* effect, Vec3d point, std::int64_t seed = 3, double scale = 1.0)
    {
        Arguments.Set(0, AuthoredValue::DataAsset(AssetRef{ AssetType::Data, effect }));
        Arguments.Set(1, VectorValue(point));
        Arguments.Set(3, AuthoredValue::Int(seed));
        Arguments.Set(4, AuthoredValue::Float(scale));
        Invocation.Arguments = &Arguments;
    }
};

struct AttachCall
{
    AuthoredArguments Arguments{ 10 };
    VerbInvocation Invocation;

    AttachCall(const char* effect, EntityId target, LeaseOwner holder, LeaseStep step = LeaseStep::Acquire)
    {
        Arguments.Set(0, AuthoredValue::DataAsset(AssetRef{ AssetType::Data, effect }));
        Arguments.Set(1, AuthoredValue::Entity(target));
        Arguments.Set(5, AuthoredValue::Enum("world"));
        Arguments.Set(6, AuthoredValue::Enum("destroy"));
        Arguments.Set(7, AuthoredValue::Enum("expire"));
        Arguments.Set(8, AuthoredValue::Int(4));
        Invocation.Arguments = &Arguments;
        Invocation.Owner = holder;
        Invocation.Step = step;
    }
};

constexpr const char* kSmokePath = "asset://fx/smoke.sdata";
constexpr const char* kDebrisPath = "asset://fx/debris.sdata";

// A presenting machine's World: effects resident, a runtime installed.
struct PresentingHost
{
    explicit PresentingHost(const ParticleLimits& limits = {}, bool presents = true)
    {
        (void)Effects.Register(kImpactPath, std::string(kParticleEffectType),
                         ParticleTestContent::Compile(R"({ "emitters": [ { "bursts": [ { "count": 4 } ],
                             "lifetime": [1, 1] } ] })"));
        (void)Effects.Register(kSmokePath, std::string(kParticleEffectType),
                               ParticleTestContent::Compile(R"({ "emitters": [ { "rate": 10, "lifetime": [1, 1] } ] })"));
        (void)Effects.Register(kDebrisPath, std::string(kParticleEffectType),
                               ParticleTestContent::Compile(R"({ "emitters": [ { "bursts": [ { "count": 4 } ],
                                   "lifetime": [1, 1], "collides": true } ] })"));
        if (presents)
            Entities.AddResource<ParticleRuntime>(limits);
        Verbs.SetDataAssets(&Effects);
    }

    VerbAdmission Emit(const EmitCall& call)
    {
        return CallGeneratedVerb(Particles, AuthoredApiDefinition<ParticleOperations>::Name_Emit, call.Invocation)
            .Status;
    }

    VerbAdmission Attach(const AttachCall& call)
    {
        return CallGeneratedVerb(Particles, AuthoredApiDefinition<ParticleOperations>::Name_Attach, call.Invocation)
            .Status;
    }

    DataAssetCache Effects;
    World Entities;
    VerbRegistry Catalog;
    VerbDispatcher Verbs{ Catalog };
    ParticleOperations Particles{ Entities, Verbs };
};
} // namespace

TEST(ParticleVerbs, EmitQueuesASpawnTheNextUpdateStarts)
{
    PresentingHost host;
    EXPECT_EQ(host.Emit(EmitCall(kImpactPath, Vec3d(1.0f, 2.0f, 3.0f))), VerbAdmission::Accepted);
    ParticleRuntime& runtime = host.Entities.GetResource<ParticleRuntime>();
    EXPECT_EQ(runtime.PendingRequests(), 1u);
    EXPECT_EQ(runtime.ActiveEffects(), 0u) << "the verb only queues";
    runtime.Update(host.Effects, 0.0);
    ASSERT_EQ(runtime.Started().size(), 1u);
    const ParticleEffectInstance* started = runtime.Find(runtime.Started()[0]);
    EXPECT_EQ(started->Frame.Origin, Vec3d(1.0f, 2.0f, 3.0f));
    EXPECT_EQ(started->Frame.Axis, Vec3d::Up()) << "no normal faces up";
    EXPECT_EQ(started->Seed, 3u);
    EXPECT_EQ(runtime.LiveParticles(), 4u);
    runtime.Clear();
}

TEST(ParticleVerbs, AnEffectAskedForStartsThoughNothingElseHoldsItAnyMore)
{
    PresentingHost host;
    AssetStoreTable stores;
    stores.Add(AssetType::Data, AssetArity::Single, host.Effects);
    host.Entities.SetResource(std::move(stores));
    ASSERT_EQ(host.Emit(EmitCall(kImpactPath, Vec3d::Zero())), VerbAdmission::Accepted);

    // Registered with one reference, which stands for whoever asked.
    host.Effects.Release(host.Effects.Find(kImpactPath));
    ASSERT_TRUE(host.Effects.Find(kImpactPath).IsValid()) << "the request holds what it will show";
    ParticleRuntime& runtime = host.Entities.GetResource<ParticleRuntime>();
    runtime.Update(host.Effects, 0.0);
    EXPECT_EQ(runtime.LiveParticles(), 4u);
    runtime.Clear();
    EXPECT_FALSE(host.Effects.Find(kImpactPath).IsValid()) << "and lets it go once it has been shown";
}

TEST(ParticleVerbs, EmitFallsTheWayItsInvocationSays)
{
    PresentingHost host;
    const GravityFrame wall = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    for (const std::optional<GravityFrame>& told : { std::optional<GravityFrame>{}, std::optional(GravityFrame{}),
                                                     std::optional(wall) })
    {
        const GravityFrame falls = told.value_or(GravityFrame{});
        EmitCall call(kImpactPath, Vec3d::Zero());
        call.Invocation.GravityFrame = told ? &*told : nullptr;
        ASSERT_EQ(host.Emit(call), VerbAdmission::Accepted);
        ParticleRuntime& runtime = host.Entities.GetResource<ParticleRuntime>();
        runtime.Update(host.Effects, 0.0);
        ASSERT_EQ(runtime.Started().size(), 1u);
        const ParticleEmitterFrame& frame = runtime.Find(runtime.Started()[0])->Frame;
        EXPECT_TRUE(SameFrameBytes(frame.GravityFrame, falls));
        EXPECT_LT((frame.Axis - UpOf(falls)).Magnitude(), 1.0e-6f) << "no normal faces its own up";
        runtime.Clear();
    }
}

TEST(ParticleVerbs, EmitPlaysAtTheScaleItIsGiven)
{
    PresentingHost host;
    ASSERT_EQ(host.Emit(EmitCall(kImpactPath, Vec3d::Zero(), 3, 0.25)), VerbAdmission::Accepted);
    ParticleRuntime& runtime = host.Entities.GetResource<ParticleRuntime>();
    runtime.Update(host.Effects, 0.0);
    ASSERT_EQ(runtime.Started().size(), 1u);
    EXPECT_EQ(runtime.Find(runtime.Started().front())->Scale, 0.25f);
}

TEST(ParticleVerbs, EmitPlaysInTheColorItIsGivenAndAsAuthoredWithout)
{
    PresentingHost host;
    EmitCall red(kImpactPath, Vec3d::Zero());
    red.Arguments.Set(5, VectorValue(Vec3d(1.0f, 0.25f, 0.0f)));
    ASSERT_EQ(host.Emit(red), VerbAdmission::Accepted);
    ASSERT_EQ(host.Emit(EmitCall(kImpactPath, Vec3d::Zero())), VerbAdmission::Accepted);
    ParticleRuntime& runtime = host.Entities.GetResource<ParticleRuntime>();
    runtime.Update(host.Effects, 0.0);
    ASSERT_EQ(runtime.Started().size(), 2u);
    EXPECT_EQ(runtime.Find(runtime.Started()[0])->Color, Vec3d(1.0f, 0.25f, 0.0f));
    EXPECT_EQ(runtime.Find(runtime.Started()[1])->Color, Vec3d::One());
}

TEST(ParticleVerbs, AMachineThatPresentsNothingAnswersUnavailable)
{
    PresentingHost host({}, false);
    EXPECT_EQ(host.Emit(EmitCall(kImpactPath, Vec3d::Zero())), VerbAdmission::Unavailable);
}

TEST(ParticleVerbs, EmitRefusesWhatItCannotPlay)
{
    PresentingHost host({ .SpawnRequests = 2 });
    EXPECT_EQ(host.Emit(EmitCall("asset://fx/missing.sdata", Vec3d::Zero())), VerbAdmission::Refused);
    EXPECT_EQ(host.Emit(EmitCall(kImpactPath, Vec3d(std::numeric_limits<float>::infinity(), 0.0f, 0.0f))),
              VerbAdmission::InvalidArguments);
    EXPECT_EQ(host.Emit(EmitCall(kImpactPath, Vec3d::Zero())), VerbAdmission::Accepted);
    EXPECT_EQ(host.Emit(EmitCall(kImpactPath, Vec3d::Zero())), VerbAdmission::Accepted);
    EXPECT_EQ(host.Emit(EmitCall(kImpactPath, Vec3d::Zero())), VerbAdmission::QueueFull)
        << "past the frame's requests, visibly refused";
    ParticleRuntime& runtime = host.Entities.GetResource<ParticleRuntime>();
    runtime.Update(host.Effects, 0.0);
    EXPECT_EQ(runtime.LastUpdate().RefusedRequests, 1u);
    EXPECT_EQ(runtime.ActiveEffects(), 2u);
    runtime.Clear();
}

TEST(ParticleVerbs, TheEngineDeclaresEmitAsACosmeticVerb)
{
    World entities;
    InstallAuthoredVocabulary(entities);
    ASSERT_TRUE(InstallEngineVocabulary(entities));
    const VerbRegistry& catalog = *FindVerbRegistry(entities);
    const VerbDefinition* emit = catalog.Get(catalog.Find("vfx.emit"));
    ASSERT_NE(emit, nullptr);
    EXPECT_EQ(emit->Scope, AuthoredScope::Cosmetic);
    EXPECT_EQ(emit->Kind, VerbKind::Instant);
}

TEST(ParticleSystem, RegisteringSizesTheRuntimeFromWhatWasSetBeforeStartup)
{
    DataAssetCache effects;
    World entities;
    EngineSchedule schedule;
    ConsoleRegistry console;
    LoggingProvider logging;
    // A startup line runs before systems register; the value waits for the cvar.
    EXPECT_EQ(console.SetCVarFromString("particles.capacity", "100", { .Description = "test" }, ConsolePhase::EngineReady)
                  .Status,
              ConsoleStatus::Deferred);
    (void)console.SetCVarFromString("particles.block_size", "8", { .Description = "test" }, ConsolePhase::EngineReady);
    ParticleSystem& system = RegisterParticleSystem(schedule, entities, effects, console, logging);
    const ParticleRuntime& runtime = entities.GetResource<ParticleRuntime>();
    EXPECT_EQ(runtime.Blocks().BlockSize(), 8u);
    EXPECT_EQ(runtime.Blocks().Capacity(), 104u) << "rounded up to whole blocks";
    EXPECT_EQ(runtime.Limits().Effects, ParticleLimits{}.Effects);

    EXPECT_TRUE(console.SetCVar("particles.max_step", 0.25, { .Description = "test" }, ConsolePhase::EngineReady, true)
                    .Succeeded());
    EXPECT_FLOAT_EQ(system.Settings.MaxStepSeconds, 0.25f) << "the step's clamp is live";
    EXPECT_TRUE(console.SetCVar("particles.max_collision_rays", std::int64_t{ 64 }, { .Description = "test" },
                                ConsolePhase::SystemsRegistered, true)
                    .Succeeded());
    EXPECT_EQ(system.Settings.MaxCollisionRays, 64u) << "the ray budget is live";
    EXPECT_TRUE(console.SetCVar("particles.max_contact_effects", std::int64_t{ 5 }, { .Description = "test" },
                                ConsolePhase::SystemsRegistered, true)
                    .Succeeded());
    EXPECT_EQ(system.Settings.MaxContactEffects, 5u);
    EXPECT_FALSE(console.SetCVar("particles.capacity", std::int64_t{ 50 }, { .Description = "test" },
                                 ConsolePhase::SystemsRegistered, false)
                     .Succeeded())
        << "the pool's size is fixed once systems are registered";
}

TEST(ParticleVerbs, EmitRefusesAnEffectThatWouldNeverEnd)
{
    PresentingHost host;
    EXPECT_EQ(host.Emit(EmitCall(kSmokePath, Vec3d::Zero())), VerbAdmission::Refused)
        << "nothing would stop it: an endless effect needs vfx.attach or a placed emitter";
}

TEST(ParticleVerbs, AttachQueuesAHeldEffectAndReleaseEndsItByItsPolicy)
{
    PresentingHost host;
    const EntityId target = host.Entities.CreateEntity();
    const LeaseOwner holder{ .Entity = target, .Key = 7 };
    EXPECT_EQ(host.Attach(AttachCall(kSmokePath, target, holder)), VerbAdmission::Accepted)
        << "an endless effect is what a lease is for";
    ParticleRuntime& runtime = host.Entities.GetResource<ParticleRuntime>();
    ASSERT_EQ(runtime.PendingRequests(), 1u);
    runtime.Update(host.Effects, 0.0);
    ASSERT_EQ(runtime.Started().size(), 1u);
    const ParticleEffectHandle held = runtime.Started()[0];
    const ParticleEffectInstance& instance = *runtime.Find(held);
    EXPECT_EQ(instance.Kind, ParticleInstanceKind::Held);
    EXPECT_EQ(instance.Anchor.Entity, target);
    EXPECT_EQ(instance.Holder, holder);
    EXPECT_EQ(instance.OnRelease, ParticleEndPolicy::Destroy);
    EXPECT_EQ(instance.Seed, 4u);

    EXPECT_EQ(host.Attach(AttachCall(kSmokePath, target, holder)), VerbAdmission::Accepted);
    EXPECT_EQ(runtime.PendingRequests(), 0u) << "acquired again for the same holder, the same effect keeps playing";
    EXPECT_TRUE(runtime.Contains(held));

    EXPECT_EQ(host.Attach(AttachCall(kSmokePath, target, holder, LeaseStep::Release)), VerbAdmission::Accepted);
    EXPECT_FALSE(runtime.Contains(held)) << "released, it ends as its release policy says: at once";
}

TEST(ParticleVerbs, AttachAcquiredAgainWithOtherArgumentsStartsOverWithThem)
{
    PresentingHost host;
    const EntityId target = host.Entities.CreateEntity();
    const LeaseOwner holder{ .Entity = target, .Key = 7 };
    ParticleRuntime& runtime = host.Entities.GetResource<ParticleRuntime>();
    ASSERT_EQ(host.Attach(AttachCall(kSmokePath, target, holder)), VerbAdmission::Accepted);
    runtime.Update(host.Effects, 0.0);
    ASSERT_EQ(runtime.Started().size(), 1u);
    ParticleEffectHandle held = runtime.Started()[0];

    struct Change
    {
        const char* Name;
        std::size_t Argument;
        AuthoredValue Value;
    };
    const Change changes[] = {
        { "offset", 3, VectorValue(Vec3d(0.0f, 1.0f, 0.0f)) },
        { "release policy", 6, AuthoredValue::Enum("expire") },
        { "target-lost policy", 7, AuthoredValue::Enum("destroy") },
        { "seed", 8, AuthoredValue::Int(9) },
        { "color", 9, VectorValue(Vec3d(1.0f, 0.5f, 0.0f)) },
    };
    AttachCall call(kSmokePath, target, holder);
    for (const Change& change : changes)
    {
        call.Arguments.Set(change.Argument, change.Value);
        ASSERT_EQ(host.Attach(call), VerbAdmission::Accepted) << change.Name;
        runtime.Update(host.Effects, 0.0);
        ASSERT_EQ(runtime.Started().size(), 1u) << change.Name << " is a different acquire, so it starts afresh";
        EXPECT_NE(runtime.Started()[0], held) << change.Name;
        held = runtime.Started()[0];
    }
    const ParticleEffectInstance& instance = *runtime.Find(held);
    EXPECT_EQ(instance.Anchor.Offset.Position, Vec3d(0.0f, 1.0f, 0.0f));
    EXPECT_EQ(instance.OnRelease, ParticleEndPolicy::Expire);
    EXPECT_EQ(instance.OnLost, ParticleEndPolicy::Destroy);
    EXPECT_EQ(instance.Seed, 9u);
    EXPECT_EQ(instance.Color, Vec3d(1.0f, 0.5f, 0.0f));

    call.Arguments.Set(8, AuthoredValue::Int(0));
    EXPECT_EQ(host.Attach(call), VerbAdmission::Accepted);
    EXPECT_EQ(runtime.PendingRequests(), 0u) << "a seed of zero names none, so it matches the one playing";
    EXPECT_TRUE(runtime.Contains(held));
}

TEST(ParticleVerbs, AnAttachThatIsAskedForAgainHoldsOnlyTheEffectItWillShow)
{
    PresentingHost host;
    AssetStoreTable stores;
    stores.Add(AssetType::Data, AssetArity::Single, host.Effects);
    host.Entities.SetResource(std::move(stores));
    const EntityId target = host.Entities.CreateEntity();
    const LeaseOwner holder{ .Entity = target, .Key = 7 };
    ASSERT_EQ(host.Attach(AttachCall(kSmokePath, target, holder)), VerbAdmission::Accepted);
    ASSERT_EQ(host.Attach(AttachCall(kImpactPath, target, holder)), VerbAdmission::Accepted);

    host.Effects.Release(host.Effects.Find(kSmokePath));
    host.Effects.Release(host.Effects.Find(kImpactPath));
    EXPECT_FALSE(host.Effects.Find(kSmokePath).IsValid()) << "its request was withdrawn";
    EXPECT_TRUE(host.Effects.Find(kImpactPath).IsValid());
    ParticleRuntime& runtime = host.Entities.GetResource<ParticleRuntime>();
    runtime.Update(host.Effects, 0.0);
    EXPECT_EQ(runtime.Started().size(), 1u);
    runtime.Clear();
}

TEST(ParticleVerbs, AttachRefusesWhatItCannotFollowAndARefusalHoldsNothing)
{
    PresentingHost host;
    const EntityId target = host.Entities.CreateEntity();
    const LeaseOwner holder{ .Entity = target, .Key = 7 };
    ParticleRuntime& runtime = host.Entities.GetResource<ParticleRuntime>();
    ASSERT_EQ(host.Attach(AttachCall(kSmokePath, target, holder)), VerbAdmission::Accepted);

    AttachCall socket(kSmokePath, target, holder);
    socket.Arguments.Set(2, AuthoredValue::String("hand_r"));
    EXPECT_EQ(host.Attach(socket), VerbAdmission::Refused) << "a target with no rig has no socket to follow";
    EXPECT_EQ(runtime.PendingRequests(), 0u) << "and the refusal let go of what the holder held before";

    const EntityId dead = host.Entities.CreateEntity();
    host.Entities.DestroyEntity(dead);
    EXPECT_EQ(host.Attach(AttachCall(kSmokePath, dead, holder)), VerbAdmission::UnresolvedReference);
    EXPECT_EQ(host.Attach(AttachCall("asset://fx/missing.sdata", target, holder)), VerbAdmission::Refused);
    AttachCall local(kDebrisPath, target, holder);
    local.Arguments.Set(5, AuthoredValue::Enum("local"));
    EXPECT_EQ(host.Attach(local), VerbAdmission::Refused) << "an effect that collides plays only in world space";
    EXPECT_EQ(host.Attach(AttachCall(kDebrisPath, target, holder)), VerbAdmission::Accepted);

    PresentingHost dedicated({}, false);
    const EntityId elsewhere = dedicated.Entities.CreateEntity();
    EXPECT_EQ(dedicated.Attach(AttachCall(kSmokePath, elsewhere, { .Entity = elsewhere, .Key = 1 })),
              VerbAdmission::Unavailable);
}

TEST(ParticleVerbs, TheEngineDeclaresAttachAsACosmeticLease)
{
    World entities;
    InstallAuthoredVocabulary(entities);
    ASSERT_TRUE(InstallEngineVocabulary(entities));
    const VerbRegistry& catalog = *FindVerbRegistry(entities);
    const VerbDefinition* attach = catalog.Get(catalog.Find("vfx.attach"));
    ASSERT_NE(attach, nullptr);
    EXPECT_EQ(attach->Scope, AuthoredScope::Cosmetic);
    EXPECT_EQ(attach->Kind, VerbKind::Lease);
}
