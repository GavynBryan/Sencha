// Held movement from abilities: a burst drives the character along its aim for a
// time or while held, a tether pulls it toward an anchor and ends when the anchor
// goes, a mode lease holds a locomotion mode, and replay steps all of it through
// the kernel the live tick uses. A phase waits on what it holds completing, and
// an activation ends when the target it grabbed is gone.

#include "GeneratedVerbCall.h"
#include <abilities/AbilityDefinitionData.h>
#include <abilities/AbilityDefinitionResolve.h>
#include <abilities/AbilityKit.h>
#include <app/EngineVocabulary.h>
#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeSet.h>
#include <app/EngineVocabularyBindings.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <authored/VerbBindingCompiler.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <controller/LookOrientation.h>
#include <core/json/JsonParser.h>
#include <effects/EffectRegistry.h>
#include <effects/EffectSystem.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <ecs/StoragePartitionSet.h>
#include <input/InputActionRegistry.h>
#include <input/InputActionSource.h>
#include <input/InputActionState.h>
#include <input/InputActionVocabulary.h>
#include <movement/CharacterTickStep.h>
#include <movement/LocomotionSystem.h>
#include <movement/JumpExecutionSystem.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementModeSystems.h>
#include <movement/MotionComposition.h>
#include <movement/HeldMotionStep.h>
#include <movement/MovementIntent.h>
#include <movement/MovementRegistration.h>
#include <movement/MovementVerbs.h>
#include <movement/components/CharacterMovement.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/CharacterController.h>
#include <time/ActorTimeSystem.h>
#include <time/SimClock.h>
#include <world/ComponentRegistrar.h>
#include <world/GravityFrame.h>
#include <world/RuntimeComponentSchema.h>
#include <world/transform/TransformComponents.h>

#include "StillModeStep.h"
#include "TurnedUps.h"

#include <gtest/gtest.h>

#include <memory>

namespace
{
constexpr float kDt = 1.0f / 60.0f;
constexpr std::uint8_t kFire = 0;

const StoragePartitionSet& Partitions()
{
    static const StoragePartitionSet partitions = [] {
        StoragePartitionSet value;
        value.Add(StoragePartitionId::Default());
        return value;
    }();
    return partitions;
}

class AbilityMovement : public ::testing::Test
{
protected:
    AbilityMovement()
    {
        ComponentRegistrar registrar(Entities);
        RegisterEngineComponents(registrar);
        RegisterMovement(Entities);
        RegisterAbilityKit(Entities);
        InstallAuthoredVocabulary(Entities);
        EXPECT_TRUE(InstallEngineVocabulary(Entities));
        Actions.Rebuild(std::vector<InputActionDefinition>{ { .Name = "Input.PrimaryFire" } });
        Entities.SetResource(InputActionVocabulary{ &Actions, 1 });
        Entities.AddResource<InputActionState>().Configure(1);
        Flight = Entities.GetResource<LocomotionModeRegistry>().Register<FlightSession>("movement.mode.flight",
                                                                                        &StillModeStep);

        Verbs = std::make_unique<VerbDispatcher>(*FindVerbRegistry(Entities));
        Queries = std::make_unique<AuthoredQueryDispatcher>(*FindAuthoredQueryRegistry(Entities));
        Bindings = std::make_unique<EngineVocabularyBindings>(Entities, Clock, *Verbs);
        Host = AbilityHost{ .Verbs = Verbs.get(), .Queries = Queries.get() };

        BodyDesc floor;
        floor.Shape = CollisionShape::MakeBox(Vec3d(50.0f, 0.5f, 50.0f));
        floor.Motion = BodyMotion::Static;
        floor.Layer = CollisionLayer::Static;
        (void)Physics.AddBody(floor);
        Character = Spawn();
    }

    EntityId Spawn()
    {
        const EntityId character = Entities.CreateEntity();
        Entities.AddComponent<LocalTransform>(
            character, LocalTransform{ Transform3f{ Vec3d(0.0f, 1.5f, 0.0f), Quatf::Identity(), Vec3d::One() } });
        Entities.AddComponent<CharacterController>(character, CharacterController{});
        Entities.AddComponent<CharacterMovement>(
            character, CharacterMovement{ .Mode = Entities.GetResource<LocomotionModeRegistry>().FreeMode() });
        Entities.AddComponent<LookOrientation>(character, LookOrientation{});
        Entities.AddComponent<InputActionSourceRef>(character, InputActionSourceRef{});
        Entities.AddComponent<AbilityGrants>(character, AbilityGrants{});
        Movers.Reconcile(Entities, Partitions());
        return character;
    }

    void Grant(std::string_view json)
    {
        AbilityDeclaration declaration;
        std::vector<AssetRef> dependencies;
        std::vector<AbilityDiagnostic> diagnostics;
        ASSERT_TRUE(CompileAbilityDeclaration(*JsonParse(json), declaration, dependencies, diagnostics))
            << diagnostics.front().Message;
        AbilityDefinition definition;
        ASSERT_TRUE(ResolveAbilityDeclaration(declaration, "asset://abilities/held.sdata",
                                              MakeAbilityResolveEnvironment(Entities), definition, diagnostics))
            << diagnostics.front().Path << " " << diagnostics.front().Message;
        const AbilityId ability =
            Entities.GetResource<AbilityRegistry>().Define("asset://abilities/held.sdata", std::move(definition));
        const std::uint16_t entry = Entities.GetResource<AbilityGrantEntries>().Intern({ "g", ability, {} });
        (void)GrantAbility(Entities, Character, ability, AbilityGrantKind::Authored, entry);
    }

    // One fixed tick: input, the actor clock, abilities, attributes and effects, then movement and the motor.
    void Step(std::vector<InputActionEdge> edges = {})
    {
        InputActionState& state = Entities.GetResource<InputActionState>();
        std::span<InputActionValue> values = state.BeginTick(Now);
        for (const InputActionEdge& edge : edges)
        {
            Held = edge.Kind == InputEdgeKind::Press;
            (void)state.TickEdgeStorage().Append(edge);
        }
        values[0].Flags = Held ? InputActionFlags::Held : InputActionFlags::None;
        Verbs->ReleaseAbandoned(Entities, Now);
        AdvanceActorTime(Entities, Now);
        RunAbilityPass(Entities, Host, FixedSimTime{ .DeltaSeconds = kDt, .TickIndex = Now }, nullptr, Settings);
        ResolveAttributesWithEffects(Entities);
        TickEffects(Entities);
        Modes.Step(Entities);
        Transitions.Step(Entities);
        Locomotion.Step(Entities, kDt);
        Jump.Step(Entities, kDt);
        Sessions.Step(Entities, kDt);
        Composition.Step(Entities);
        Movers.Reconcile(Entities, Partitions());
        Movers.Drive(Entities, Partitions(), kDt);
        ++Now;
    }

    void Steps(int count)
    {
        for (int i = 0; i < count; ++i)
            Step();
    }

    [[nodiscard]] Vec3d Position(EntityId entity) const
    {
        return static_cast<const World&>(Entities).TryGet<LocalTransform>(entity)->Value.Position;
    }

    [[nodiscard]] const MotionBursts& Bursts() const
    {
        return *static_cast<const World&>(Entities).TryGet<MotionBursts>(Character);
    }

    // A lease taken or let go by hand, as its provider sees the call.
    VerbAdmission Lease(std::string_view lease, const LeaseOwner& owner, std::vector<AuthoredValue> arguments)
    {
        AuthoredArguments record(arguments.size());
        for (std::size_t slot = 0; slot < arguments.size(); ++slot)
            record.Set(slot, std::move(arguments[slot]));
        VerbInvocation invocation;
        invocation.Owner = owner;
        invocation.Step = arguments.empty() ? LeaseStep::Release : LeaseStep::Acquire;
        invocation.Arguments = &record;
        invocation.Tick = Now;
        return CallGeneratedVerb(Provider, lease, invocation).Status;
    }

    World Entities;
    InputActionRegistry Actions;
    LocomotionModeId Flight;
    FixedSimulationLoop Clock{ kDt };
    std::unique_ptr<VerbDispatcher> Verbs;
    std::unique_ptr<AuthoredQueryDispatcher> Queries;
    std::unique_ptr<EngineVocabularyBindings> Bindings;
    AbilityHost Host;
    AbilitySettings Settings;
    PhysicsWorld Physics;
    CharacterMoverPool Movers{ Physics };
    ModeRequestCollectionSystem Modes;
    LocomotionModeTransitionSystem Transitions;
    LocomotionSystem Locomotion;
    JumpExecutionSystem Jump;
    HeldMotionSystem Sessions;
    MotionCompositionSystem Composition;
    MovementOperations Provider{ Entities };
    EntityId Character;
    std::uint64_t Now = 0;
    bool Held = false;
};

constexpr std::string_view kLunge = R"({
    "input_default": { "action": "Input.PrimaryFire" },
    "phases": [ { "key": "p_lunge", "name": "Lunge",
        "hold": [ { "key": "o_burst", "lease": "movement.burst",
                    "arguments": { "target": { "port": "actor" }, "direction": { "port": "aim.direction" },
                                   "speed": { "const": 12 }, "seconds": { "const": 0.25 } } } ],
        "then": [ { "key": "t_done", "on": "timeout", "ticks": 40, "to": "end" } ] } ] })";

constexpr std::string_view kLungeThenRecover = R"({
    "input_default": { "action": "Input.PrimaryFire" },
    "phases": [ { "key": "p_lunge", "name": "Lunge",
        "hold": [ { "key": "o_burst", "lease": "movement.burst",
                    "arguments": { "target": { "port": "actor" }, "direction": { "port": "aim.direction" },
                                   "speed": { "const": 12 }, "seconds": { "const": 0.25 } } } ],
        "then": [ { "key": "t_done", "on": "complete", "to": "p_recover" } ] },
      { "key": "p_recover", "name": "Recover", "then": [ { "key": "t_end", "on": "timeout", "ticks": 30, "to": "end" } ] } ] })";

// Grabs what the aim strikes and is pulled toward it until it is gone.
constexpr std::string_view kGrapple = R"({
    "input_default": { "action": "Input.PrimaryFire" },
    "locals": [ { "key": "l_hit", "name": "Hit", "type": "hit" } ],
    "cancel_on": [ { "key": "c_lost", "target_lost": "l_hit" } ],
    "phases": [
      { "key": "p_aim", "name": "Aim",
        "enter": [ { "key": "o_trace", "op": "query", "query": "physics.trace", "into": "l_hit",
                     "arguments": { "origin": { "port": "aim.origin" }, "direction": { "port": "aim.direction" },
                                    "range": { "const": 30 }, "ignore": { "port": "actor" } } } ],
        "then": [ { "key": "t_grab", "to": "p_pull",
                    "when": { "key": "w_hit", "entity": { "of": { "local": "l_hit", "field": "entity" } } } },
                  { "key": "t_miss", "to": "end" } ] },
      { "key": "p_pull", "name": "Pull",
        "hold": [ { "key": "o_tether", "lease": "movement.tether",
                    "when": { "key": "w_anchor", "entity": { "of": { "local": "l_hit", "field": "entity" } } },
                    "arguments": { "target": { "port": "actor" },
                                   "anchor": { "local": "l_hit", "field": "entity" } } } ],
        "then": [ { "key": "t_free", "on": "complete", "to": "end" } ] } ] })";

constexpr std::string_view kHeldDash = R"({
    "input_default": { "action": "Input.PrimaryFire" },
    "phases": [ { "key": "p_dash", "name": "Dash",
        "hold": [ { "key": "o_burst", "lease": "movement.burst",
                    "arguments": { "target": { "port": "actor" }, "direction": { "port": "aim.direction" },
                                   "speed": { "const": 12 } } } ],
        "then": [ { "key": "t_done", "on": "timeout", "ticks": 6, "to": "end" } ] } ] })";
}

// Neither has ticked since it was turned, so nothing left over from a tick could say which way up is.
TEST_F(AbilityMovement, ALaunchRisesAlongTheCharactersOwnUp)
{
    ASSERT_TRUE(SetGravityFrame(Entities, Character, TurnedByDegrees(0.0f, 0.0f, -90.0f), { "test" }));
    MovementOperations movement(Entities);
    ASSERT_EQ(movement.Launch(Character, Vec3d(0.0f, 0.0f, -1.0f), 2.0f, 5.0f), VerbAdmission::Accepted);
    const MotionAxisOverride& thrown = *std::as_const(Entities).TryGet<MotionAxisOverride>(Character);
    EXPECT_FLOAT_EQ(thrown.UpVelocity, 5.0f);
    EXPECT_LT((thrown.PlanarVelocity - Vec3d(0.0f, 0.0f, -2.0f)).Magnitude(), 1.0e-5f);
}

TEST_F(AbilityMovement, AnImpulseRisesAlongTheCharactersOwnUp)
{
    ASSERT_TRUE(SetGravityFrame(Entities, Character, TurnedByDegrees(0.0f, 0.0f, -90.0f), { "test" }));
    MovementOperations movement(Entities);
    ASSERT_EQ(movement.Impulse(Character, Vec3d::Zero(), 0.0f, 3.0f), VerbAdmission::Accepted);
    EXPECT_LT((std::as_const(Entities).TryGet<MotionImpulse>(Character)->DeltaVelocity - Vec3d(3.0f, 0.0f, 0.0f)).Magnitude(),
              1.0e-5f);
}

TEST_F(AbilityMovement, ALungeCarriesTheCharacterAlongItsAimForItsTime)
{
    Grant(kLunge);
    Steps(20);
    const Vec3d start = Position(Character);
    Step({ { kFire, InputEdgeKind::Press }, { kFire, InputEdgeKind::Release } });
    Steps(14);
    const Vec3d travelled = Position(Character) - start;
    EXPECT_NEAR(travelled.Z, -12.0f * 0.25f, 0.1f) << "twelve metres a second for a quarter of one, along the aim";
    EXPECT_NEAR(travelled.X, 0.0f, 1e-3f);
    EXPECT_FALSE(Bursts().Slots[0].Owner.IsSet()) << "its time ran out";
    Steps(30);
    EXPECT_LT((Position(Character) - start).Z, travelled.Z) << "and the character coasts on what it was given";
}

TEST_F(AbilityMovement, AHeldBurstEndsWithItsActivation)
{
    Grant(kHeldDash);
    Steps(20);
    const Vec3d start = Position(Character);
    Step({ { kFire, InputEdgeKind::Press }, { kFire, InputEdgeKind::Release } });
    Steps(5);
    EXPECT_TRUE(Bursts().Slots[0].Owner.IsSet());
    EXPECT_NEAR((Position(Character) - start).Z, -12.0f * 6.0f / 60.0f, 0.05f) << "driven for the six ticks it was held";
    Step();
    EXPECT_FALSE(Bursts().Slots[0].Owner.IsSet()) << "the activation ended and let go of it";
}

TEST_F(AbilityMovement, ReplayStepsABurstAsTheLiveTickDid)
{
    // The same character in a World of its own, stepped only through replay's kernel.
    World kernel;
    ComponentRegistrar registrar(kernel);
    RegisterEngineComponents(registrar);
    RegisterMovement(kernel);
    PhysicsWorld physics;
    BodyDesc floor;
    floor.Shape = CollisionShape::MakeBox(Vec3d(50.0f, 0.5f, 50.0f));
    floor.Motion = BodyMotion::Static;
    floor.Layer = CollisionLayer::Static;
    (void)physics.AddBody(floor);
    CharacterMoverPool movers(physics);
    const EntityId replayed = kernel.CreateEntity();
    kernel.AddComponent<LocalTransform>(
        replayed, LocalTransform{ Transform3f{ Vec3d(0.0f, 1.5f, 0.0f), Quatf::Identity(), Vec3d::One() } });
    kernel.AddComponent<CharacterController>(replayed, CharacterController{});
    kernel.AddComponent<CharacterMovement>(
        replayed, CharacterMovement{ .Mode = kernel.GetResource<LocomotionModeRegistry>().FreeMode() });
    movers.Reconcile(kernel, Partitions());

    const auto settle = [&](std::uint64_t ticks) {
        for (std::uint64_t i = 0; i < ticks; ++i)
            StepCharacterTick(kernel, &movers, replayed, MovementIntent{}, i, kDt);
    };
    Steps(20);
    settle(20);
    const Vec3d liveStart = Position(Character);
    const Vec3d kernelStart = kernel.TryGet<LocalTransform>(replayed)->Value.Position;
    const MotionBurst burst{ .Owner = {}, .Velocity = Vec3d(0.0f, 0.0f, -10.0f), .RemainingSeconds = 0.2f,
                             .Expires = true };
    Entities.TryGet<MotionBursts>(Character)->Slots[0] = burst;
    Entities.TryGet<MotionBursts>(Character)->Slots[0].Owner = { .Entity = Character };
    kernel.TryGet<MotionBursts>(replayed)->Slots[0] = burst;
    kernel.TryGet<MotionBursts>(replayed)->Slots[0].Owner = { .Entity = replayed };
    for (std::uint64_t tick = 20; tick < 40; ++tick)
    {
        Step();
        StepCharacterTick(kernel, &movers, replayed, MovementIntent{}, tick, kDt);
    }
    const Vec3d live = Position(Character) - liveStart;
    const Vec3d replay = kernel.TryGet<LocalTransform>(replayed)->Value.Position - kernelStart;
    EXPECT_NEAR(replay.Z, live.Z, 1e-3f);
    EXPECT_FALSE(kernel.TryGet<MotionBursts>(replayed)->Slots[0].Owner.IsSet());
    movers.EvictAll(kernel);
}

TEST_F(AbilityMovement, ATetherPullsTowardItsAnchorAndEndsWhenTheAnchorGoes)
{
    const EntityId anchor = Entities.CreateEntity();
    Entities.AddComponent<LocalTransform>(
        anchor, LocalTransform{ Transform3f{ Vec3d(10.0f, 1.5f, 0.0f), Quatf::Identity(), Vec3d::One() } });
    Steps(10);
    const LeaseOwner holder{ .Entity = Character, .Key = 1 };
    ASSERT_EQ(Lease(AuthoredApiDefinition<MovementOperations>::Name_Tether, holder,
                    { AuthoredValue::Entity(Character), AuthoredValue::Entity(anchor), AuthoredValue{},
                      AuthoredValue::Float(2.0), AuthoredValue::Float(12.0) }),
              VerbAdmission::Accepted);
    Steps(90);
    const float distance = (Position(anchor) - Position(Character)).Magnitude();
    EXPECT_LT(distance, 2.2f) << "pulled in to about the rope's length";
    EXPECT_GT(distance, 1.5f) << "and no further";
    EXPECT_EQ(Provider.TetherStanding(holder), LeaseStanding::Held);
    Entities.DestroyEntity(anchor);
    Step();
    EXPECT_EQ(Provider.TetherStanding(holder), LeaseStanding::Failed);
    EXPECT_FALSE(HoldsMotion(Bursts(), *static_cast<const World&>(Entities).TryGet<TetherSession>(Character)))
        << "nothing pulls once the anchor is gone";
    EXPECT_EQ(Lease(AuthoredApiDefinition<MovementOperations>::Name_Tether, { .Entity = Character, .Key = 2 },
                    { AuthoredValue::Entity(Character), AuthoredValue{},
                      AuthoredValue::Vector({ .Components = { 0.0, 1.5, 0.0, 0.0 }, .Length = 3 }),
                      AuthoredValue::Float(2.0), AuthoredValue::Float(12.0) }),
              VerbAdmission::Accepted)
        << "a tether that has failed gives way to another";
}

TEST_F(AbilityMovement, TheTightestLeashHoldsUnlessATetherIsPulling)
{
    Steps(10);
    const EntityId far = Entities.CreateEntity();
    const EntityId near = Entities.CreateEntity();
    const Vec3d start = Position(Character);
    const Vec3d behind = start + Vec3d(-10.0f, 0.0f, 0.0f);
    const Vec3d ahead = start + Vec3d(10.0f, 0.0f, 0.0f);
    ASSERT_TRUE(HoldLeash(Entities, Character, { .Owner = { far }, .Point = ahead, .Length = 9.0f, .Speed = 8.0f }));
    ASSERT_TRUE(HoldLeash(Entities, Character, { .Owner = { near }, .Point = behind, .Length = 6.0f, .Speed = 8.0f }));
    EXPECT_FALSE(HoldLeash(Entities, Character, { .Owner = { Character }, .Point = ahead, .Length = 1.0f, .Speed = 8.0f }))
        << "both leashes are taken";
    Step();
    EXPECT_LT(Position(Character).X, start.X) << "four metres past one, one metre past the other";

    const LeaseOwner reel{ .Entity = Character, .Key = 1 };
    const float before = Position(Character).X;
    ASSERT_EQ(Lease(AuthoredApiDefinition<MovementOperations>::Name_Tether, reel,
                    { AuthoredValue::Entity(Character), AuthoredValue{},
                      AuthoredValue::Vector({ .Components = { ahead.X, ahead.Y, ahead.Z, 0.0 }, .Length = 3 }),
                      AuthoredValue::Float(2.0), AuthoredValue::Float(12.0) }),
              VerbAdmission::Accepted);
    Step();
    EXPECT_GT(Position(Character).X, before) << "what it is doing pulls, not its leashes";

    ReleaseLeash(Entities, Character, { far });
    Entities.DestroyEntity(near);
    Step();
    for (const Tether& leash : static_cast<const World&>(Entities).TryGet<TetherSession>(Character)->Leashes)
        EXPECT_FALSE(leash.Owner.IsSet()) << "let go, or its holder is gone";
}

TEST_F(AbilityMovement, ATetherRefusedForItsArrivalLeavesTheSlotAsItWas)
{
    const EntityId anchor = Entities.CreateEntity();
    Steps(10);
    const LeaseOwner holder{ .Entity = Character, .Key = 1 };
    EXPECT_EQ(Lease(AuthoredApiDefinition<MovementOperations>::Name_Tether, holder,
                    { AuthoredValue::Entity(Character), AuthoredValue::Entity(anchor), AuthoredValue{},
                      AuthoredValue::Float(2.0), AuthoredValue::Float(12.0),
                      AuthoredValue::Vector({ .Components = { 1.0, 0.0, 0.0, 0.0 }, .Length = 3 }) }),
              VerbAdmission::InvalidArguments)
        << "an anchor with no place cannot say where the reel arrives";
    EXPECT_FALSE(static_cast<const World&>(Entities).TryGet<TetherSession>(Character)->Active.Owner.IsSet());
}

TEST_F(AbilityMovement, APhaseWaitsForItsTimedBurstToComplete)
{
    Grant(kLungeThenRecover);
    Steps(20);
    Step({ { kFire, InputEdgeKind::Press }, { kFire, InputEdgeKind::Release } });
    const AbilityRecord& record = Entities.GetResource<AbilityActivations>().Record(*Entities.TryGet<ActiveAbilities>(Character), 0);
    Steps(13);
    EXPECT_EQ(record.Phase, 0u) << "still lunging: the burst has time left";
    Steps(4);
    EXPECT_EQ(record.Phase, 1u) << "the burst ran its quarter second, so the lunge completed";
    EXPECT_EQ(record.State, AbilityRecordState::Live);
}

TEST_F(AbilityMovement, CompletingNeedsAHoldThatCompletes)
{
    AbilityDeclaration declaration;
    std::vector<AssetRef> dependencies;
    std::vector<AbilityDiagnostic> diagnostics;
    ASSERT_TRUE(CompileAbilityDeclaration(*JsonParse(R"({ "phases": [ { "key": "p_slow", "name": "Slow",
        "hold": [ { "key": "o_scale", "lease": "time.scale",
                    "arguments": { "target": { "port": "actor" }, "scale": { "const": 0.5 } } } ],
        "then": [ { "key": "t_done", "on": "complete", "to": "end" } ] } ] })"),
                                          declaration, dependencies, diagnostics));
    AbilityDefinition definition;
    EXPECT_FALSE(ResolveAbilityDeclaration(declaration, "asset://abilities/slow.sdata",
                                           MakeAbilityResolveEnvironment(Entities), definition, diagnostics));
    EXPECT_TRUE(std::ranges::any_of(diagnostics, [](const AbilityDiagnostic& diagnostic) {
        return diagnostic.Code == "complete_unheld" && diagnostic.ElementKey == "t_done";
    })) << "time.scale is held until let go, so 'on complete' would never come";
}

TEST_F(AbilityMovement, AGrappleEndsWhenWhatItGrabbedIsGone)
{
    Bindings->BindPhysics(Physics, *Queries);
    const EntityId anchor = Entities.CreateEntity();
    Entities.AddComponent<LocalTransform>(
        anchor, LocalTransform{ Transform3f{ Vec3d(0.0f, 1.5f, -8.0f), Quatf::Identity(), Vec3d::One() } });
    BodyDesc post;
    post.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f));
    post.Position = Vec3d(0.0f, 1.5f, -8.0f);
    post.Motion = BodyMotion::Static;
    post.Layer = CollisionLayer::Static;
    post.UserData = PackEntity(anchor);
    (void)Physics.AddBody(post);
    Grant(kGrapple);
    Steps(10);
    Step({ { kFire, InputEdgeKind::Press }, { kFire, InputEdgeKind::Release } });
    Steps(5);
    const AbilityRecord& record = Entities.GetResource<AbilityActivations>().Record(*Entities.TryGet<ActiveAbilities>(Character), 0);
    ASSERT_EQ(record.Phase, 1u) << "the trace struck the post, so it pulls";
    EXPECT_TRUE(static_cast<const World&>(Entities).TryGet<TetherSession>(Character)->Active.Owner.IsSet());

    Entities.DestroyEntity(anchor);
    Step();
    EXPECT_EQ(record.State, AbilityRecordState::Lingering);
    EXPECT_EQ(record.EndReason, AbilityEndReason::TargetLost) << "what it grabbed is gone";
    EXPECT_FALSE(static_cast<const World&>(Entities).TryGet<TetherSession>(Character)->Active.Owner.IsSet());
}

TEST_F(AbilityMovement, AModeLeaseHoldsTheModeUntilLetGoOrItsHolderGoes)
{
    Steps(2);
    const LeaseOwner holder{ .Entity = Character, .Key = 1 };
    ASSERT_EQ(Lease(AuthoredApiDefinition<MovementOperations>::Name_Mode, holder,
                    { AuthoredValue::Entity(Character), AuthoredValue::String("movement.mode.flight") }),
              VerbAdmission::Accepted);
    Step();
    EXPECT_EQ(Entities.TryGet<CharacterMovement>(Character)->Mode, Flight);
    ASSERT_EQ(Lease(AuthoredApiDefinition<MovementOperations>::Name_Mode, holder, {}), VerbAdmission::Accepted);
    Step();
    EXPECT_EQ(Entities.TryGet<CharacterMovement>(Character)->Mode,
              Entities.GetResource<LocomotionModeRegistry>().FreeMode());

    const EntityId holderEntity = Entities.CreateEntity();
    ASSERT_EQ(Lease(AuthoredApiDefinition<MovementOperations>::Name_Mode, { .Entity = holderEntity },
                    { AuthoredValue::Entity(Character), AuthoredValue::String("movement.mode.flight") }),
              VerbAdmission::Accepted);
    Step();
    ASSERT_EQ(Entities.TryGet<CharacterMovement>(Character)->Mode, Flight);
    Entities.DestroyEntity(holderEntity);
    Steps(2);
    EXPECT_EQ(Entities.TryGet<CharacterMovement>(Character)->Mode,
              Entities.GetResource<LocomotionModeRegistry>().FreeMode())
        << "the holder is gone, so its mode is let go";
}

// Overclock as content and nothing else: a toggled phase holding a time scale and an
// energy drain, continued while energy lasts, cooling down when it ends.
TEST_F(AbilityMovement, OverclockDilatesUntilItsEnergyRunsOutThenCoolsDown)
{
    const GameplayTagId cooling = *Entities.GetResource<GameplayTagRegistry>().RegisterTag("Cooldown.Overclock");
    const AttributeId energy = Entities.GetResource<AttributeRegistry>().RegisterAttribute("Energy", 0.0f, 100.0f, 100.0f);
    EffectDefinition drain{};
    drain.Duration = EffectDuration::Infinite;
    drain.Period = 0.1f;
    drain.Modifiers = { { energy, ModifierOp::Add, -25.0f } };
    EffectDefinition cooldown{};
    cooldown.Duration = EffectDuration::Duration;
    cooldown.DurationSeconds = 1.0f;
    cooldown.GrantedTags = { cooling };
    EffectRegistry& effects = Entities.GetResource<EffectRegistry>();
    (void)effects.Define("asset://effects/drain.sdata", drain);
    (void)effects.Define("asset://effects/overclock_cooldown.sdata", cooldown);
    Entities.AddComponent<AttributeSet>(Character);
    (void)Entities.TryGet<AttributeSet>(Character)->Add(energy, 100.0f);
    Grant(R"({
        "input_default": { "action": "Input.PrimaryFire", "policy": "toggle" },
        "activation": [ { "key": "a_ready", "tags": { "none": ["Cooldown.Overclock"] } } ],
        "continuation": [ { "key": "c_energy", "attribute": { "name": "Energy", "above": 0 } } ],
        "cooldown": { "effect": { "data": "asset://effects/overclock_cooldown.sdata" }, "start": "on_end" },
        "phases": [ { "key": "p_on", "name": "Overclocked",
            "hold": [ { "key": "o_fast", "lease": "time.scale",
                        "arguments": { "target": { "port": "actor" }, "scale": { "const": 2 } } },
                      { "key": "o_drain", "lease": "effect.hold",
                        "arguments": { "target": { "port": "actor" },
                                       "effect": { "data": "asset://effects/drain.sdata" } } } ],
            "then": [ { "key": "t_off", "on": "release", "to": "end" } ] } ] })");
    const auto scale = [&] { return static_cast<const World&>(Entities).TryGet<ActorTime>(Character)->ScaleQ16; };
    Steps(2);
    Step({ { kFire, InputEdgeKind::Press } });
    Step();
    EXPECT_EQ(scale(), 2 * kActorTimeOne) << "dilated from the tick after it began";
    Steps(40);
    EXPECT_FLOAT_EQ(Entities.TryGet<AttributeSet>(Character)->GetCurrent(energy), 0.0f) << "drained in its own time";
    EXPECT_EQ(scale(), kActorTimeOne) << "out of energy, it ended and let its time go";
    EXPECT_GT(Entities.TryGet<GameplayTagContainer>(Character)->StackCount(cooling), 0u) << "and cools down";
    Step({ { kFire, InputEdgeKind::Press } });
    Step();
    EXPECT_EQ(scale(), kActorTimeOne) << "not while cooling down";
}

TEST_F(AbilityMovement, AReelStopsTheCharacterAtItsPointAndCompletes)
{
    const Vec3d anchor(10.0f, 6.0f, 0.0f);
    Steps(10);
    const Vec3d start = Position(Character);
    const Vec3d line = (anchor - start).Normalized();
    const Vec3d until = start + line * 5.0f;
    const LeaseOwner holder{ .Entity = Character, .Key = 1 };
    ASSERT_EQ(Lease(AuthoredApiDefinition<MovementOperations>::Name_Tether, holder,
                    { AuthoredValue::Entity(Character), AuthoredValue{},
                      AuthoredValue::Vector({ { anchor.X, anchor.Y, anchor.Z }, 3 }), AuthoredValue::Float(2.0),
                      AuthoredValue::Float(12.0), AuthoredValue::Vector({ { until.X, until.Y, until.Z }, 3 }) }),
              VerbAdmission::Accepted);
    const auto held = [&] { return static_cast<const World&>(Entities).TryGet<TetherSession>(Character)->Active.Owner.IsSet(); };
    int ticks = 0;
    while (held() && ticks < 120)
    {
        Step();
        ++ticks;
    }
    ASSERT_FALSE(held()) << "reaching its point completes the reel";
    EXPECT_NEAR((Position(Character) - until).Magnitude(), 0.0f, 0.05f);
    EXPECT_LT(ticks, 40) << "five metres at twelve metres a second";
    Step();
    EXPECT_LT(static_cast<const World&>(Entities).TryGet<KinematicState>(Character)->Velocity.Magnitude(), 1.0f)
        << "stopped dead, so letting go drops it";
}
