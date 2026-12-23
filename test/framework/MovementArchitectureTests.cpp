#include "StillModeStep.h"

#include <gtest/gtest.h>

#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagOverflow.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <movement/FreeLocomotion.h>
#include <movement/MotionComposition.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/MovementTuning.h>
#include <movement/components/MovementSessions.h>
#include <movement/MovementIntent.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementModeSystems.h>
#include <movement/MovementTags.h>
#include <world/SimulationAuthority.h>
#include <world/SimulationTimeline.h>
#include <ecs/Query.h>

#include <utility>

struct TestClingCandidate
{
    EntityId Surface;
    Vec3d Normal{0.0f, 0.0f, 1.0f};
    Vec3d Anchor{};
};
SENCHA_DECLARE_COMPONENT_TYPE(TestClingCandidate, "test.cling_candidate");

namespace
{
    struct ModeWorld
    {
        World WorldState;
        GameplayTagRegistry* Tags = nullptr;
        LocomotionModeRegistry* Modes = nullptr;
        LocomotionModeId Free;
        LocomotionModeId Flight;
        LocomotionModeId Cling;

        ModeWorld()
        {
            WorldState.RegisterComponent<GameplayTagContainer>();
            WorldState.RegisterComponent<CharacterMovement>();
            WorldState.RegisterComponent<ModeTransitionRequest>();
            WorldState.RegisterComponent<FlightSession>();
            WorldState.RegisterComponent<ClingSession>();
            WorldState.RegisterComponent<TestClingCandidate>();

            Tags = &WorldState.AddResource<GameplayTagRegistry>();
            Modes = &WorldState.AddResource<LocomotionModeRegistry>(*Tags);
            Free = Modes->RegisterFree();
            Flight = Modes->Register<FlightSession>("movement.mode.flight", &StillModeStep);
            Cling = Modes->RegisterWithCandidate<ClingSession, TestClingCandidate>(
                "movement.mode.cling",
                [](const TestClingCandidate& candidate)
                {
                    return ClingSession{
                        .Surface = candidate.Surface,
                        .SurfaceNormal = candidate.Normal,
                        .Anchor = candidate.Anchor,
                    };
                },
                &StillModeStep);
        }

        EntityId Spawn()
        {
            const EntityId entity = WorldState.CreateEntity();
            WorldState.AddComponent<GameplayTagContainer>(entity, {});
            // The mailbox comes with the component that owes it.
            WorldState.AddComponent<CharacterMovement>(entity, CharacterMovement{ .Mode = Free });
            ModeTagProjectionSystem{}.Step(WorldState);
            return entity;
        }

        // In schedule order: the transition, then the projection that tags its outcome.
        void Transition()
        {
            LocomotionModeTransitionSystem{}.Step(WorldState);
            ModeTagProjectionSystem{}.Step(WorldState);
        }
    };
}

TEST(MovementModeMailboxTest, HigherClassReplacesAndSameClassIsFirstWriteWins)
{
    ModeWorld fixture;
    const EntityId entity = fixture.Spawn();

    EXPECT_TRUE(RequestLocomotionMode(
        fixture.WorldState, entity, fixture.Flight, ModeRequestClass::Automatic));
    EXPECT_FALSE(RequestLocomotionMode(
        fixture.WorldState, entity, fixture.Free, ModeRequestClass::Automatic));
    EXPECT_TRUE(RequestLocomotionMode(
        fixture.WorldState, entity, fixture.Cling, ModeRequestClass::Explicit));
    EXPECT_FALSE(RequestLocomotionMode(
        fixture.WorldState, entity, fixture.Flight, ModeRequestClass::Explicit));
    EXPECT_TRUE(RequestLocomotionMode(
        fixture.WorldState, entity, fixture.Free, ModeRequestClass::Forced));

    const ModeTransitionRequest* request =
        std::as_const(fixture.WorldState).TryGet<ModeTransitionRequest>(entity);
    ASSERT_NE(request, nullptr);
    EXPECT_EQ(request->Target, fixture.Free);
    EXPECT_EQ(request->Class, ModeRequestClass::Forced);
}

TEST(MovementModeTransitionTest, CandidateBecomesSessionAtomically)
{
    ModeWorld fixture;
    const EntityId entity = fixture.Spawn();
    const EntityId surface{42, 7};
    fixture.WorldState.AddComponent<TestClingCandidate>(entity, TestClingCandidate{
        .Surface = surface,
        .Normal = Vec3d(0.0f, 0.0f, -1.0f),
        .Anchor = Vec3d(1.0f, 2.0f, 3.0f),
    });

    ASSERT_TRUE(RequestLocomotionMode(
        fixture.WorldState, entity, fixture.Cling, ModeRequestClass::Explicit));
    fixture.Transition();

    const CharacterMovement* movement =
        std::as_const(fixture.WorldState).TryGet<CharacterMovement>(entity);
    const ClingSession* session =
        std::as_const(fixture.WorldState).TryGet<ClingSession>(entity);
    const GameplayTagContainer* tags =
        std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(entity);
    ASSERT_NE(movement, nullptr);
    ASSERT_NE(session, nullptr);
    ASSERT_NE(tags, nullptr);
    EXPECT_EQ(movement->Mode, fixture.Cling);
    EXPECT_EQ(session->Surface, surface);
    EXPECT_EQ(session->SurfaceNormal, Vec3d(0.0f, 0.0f, -1.0f));
    EXPECT_EQ(session->Anchor, Vec3d(1.0f, 2.0f, 3.0f));
    EXPECT_FALSE(fixture.WorldState.HasComponent<TestClingCandidate>(entity));
    EXPECT_TRUE(tags->HasExact(fixture.Modes->Find(fixture.Cling)->ActiveTag));
    EXPECT_FALSE(tags->HasExact(fixture.Modes->Find(fixture.Free)->ActiveTag));
}

TEST(MovementModeTransitionTest, MissingCandidateLeavesCurrentModeIntact)
{
    ModeWorld fixture;
    const EntityId entity = fixture.Spawn();

    ASSERT_TRUE(RequestLocomotionMode(
        fixture.WorldState, entity, fixture.Cling, ModeRequestClass::Explicit));
    fixture.Transition();

    const CharacterMovement* movement =
        std::as_const(fixture.WorldState).TryGet<CharacterMovement>(entity);
    const GameplayTagContainer* tags =
        std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(entity);
    ASSERT_NE(movement, nullptr);
    ASSERT_NE(tags, nullptr);
    EXPECT_EQ(movement->Mode, fixture.Free);
    EXPECT_FALSE(fixture.WorldState.HasComponent<ClingSession>(entity));
    EXPECT_TRUE(tags->HasExact(fixture.Modes->Find(fixture.Free)->ActiveTag));
}

TEST(MotionCompositionTest, ComposesRelativeChannelsSupportAndImpulse)
{
    LocomotionOutput locomotion{
        .Velocity = Vec3d(3.0f, 2.0f, 0.0f),
        .UpAxis = Vec3d(0.0f, 1.0f, 0.0f),
        .GravityScale = 0.5f,
    };
    SupportState support;
    support.Kind = SupportKind::Stable;
    support.SurfaceVelocity = Vec3d(1.0f, 4.0f, 0.0f);
    MotionAxisOverride overrides;
    overrides.HasPlanar = true;
    overrides.PlanarVelocity = Vec3d(10.0f, 99.0f, 0.0f);
    overrides.HasUp = true;
    overrides.UpVelocity = 5.0f;
    MotionImpulse impulses{ .DeltaVelocity = Vec3d(0.0f, 1.0f, 2.0f) };

    const MotionRequest request = ComposeMotion(locomotion, &support, overrides, impulses);
    EXPECT_EQ(request.UpAxis, Vec3d(0.0f, 1.0f, 0.0f));
    EXPECT_EQ(request.Velocity, Vec3d(11.0f, 10.0f, 2.0f));
    EXPECT_FLOAT_EQ(request.GravityScale, 0.5f);
}

// The limit is on the total, whatever added to it, and keeps its direction.
TEST(MotionCompositionTest, TheTotalIsHeldToTheSpeedLimitInItsOwnDirection)
{
    LocomotionOutput locomotion{ .Velocity = Vec3d(10.0f, -20.0f, 0.0f), .SpeedLimit = 10.0f };
    SupportState support;
    support.Kind = SupportKind::Stable;
    support.SurfaceVelocity = Vec3d(10.0f, 0.0f, 0.0f);
    const MotionImpulse thrown{ .DeltaVelocity = Vec3d(10.0f, -20.0f, 0.0f) };

    const MotionRequest held = ComposeMotion(locomotion, &support, MotionAxisOverride{}, thrown);
    EXPECT_NEAR(held.Velocity.X, 6.0f, 1e-4f);
    EXPECT_NEAR(held.Velocity.Y, -8.0f, 1e-4f);
    EXPECT_FLOAT_EQ(held.SpeedLimit, 10.0f);

    locomotion.SpeedLimit = 50.0f;
    EXPECT_EQ(ComposeMotion(locomotion, &support, MotionAxisOverride{}, thrown).Velocity, Vec3d(30.0f, -40.0f, 0.0f))
        << "at the limit exactly, nothing is taken away";
}

// A limit of zero would hold a character in the air, gravity included.
TEST(MotionCompositionTest, ALimitBelowTheMinimumComposesToTheMinimumAndStillMoves)
{
    for (const float asked : { 0.0f, -5.0f, kMinimumCharacterSpeedLimit * 0.5f })
    {
        const LocomotionOutput locomotion{ .Velocity = Vec3d(0.0f, -20.0f, 0.0f), .SpeedLimit = asked };
        const MotionRequest held = ComposeMotion(locomotion, nullptr, MotionAxisOverride{}, MotionImpulse{});
        EXPECT_FLOAT_EQ(held.SpeedLimit, kMinimumCharacterSpeedLimit) << asked;
        EXPECT_NEAR(held.Velocity.Magnitude(), kMinimumCharacterSpeedLimit, 1e-4f) << asked;
        EXPECT_LT(held.Velocity.Y, 0.0f) << asked << ": falls";
    }
    const LocomotionOutput atTheMinimum{ .Velocity = Vec3d(0.0f, -20.0f, 0.0f),
                                         .SpeedLimit = kMinimumCharacterSpeedLimit };
    EXPECT_FLOAT_EQ(ComposeMotion(atTheMinimum, nullptr, MotionAxisOverride{}, MotionImpulse{}).SpeedLimit,
                    kMinimumCharacterSpeedLimit);
}

TEST(MotionCompositionTest, RecordsWhetherAnActionReplacedThePlanarChannel)
{
    const LocomotionOutput locomotion{ .Velocity = Vec3d(3.0f, 0.0f, 0.0f) };

    MotionAxisOverride jumpOnly;
    jumpOnly.HasUp = true;
    jumpOnly.UpVelocity = 5.0f;
    EXPECT_FALSE(ComposeMotion(locomotion, nullptr, jumpOnly, MotionImpulse{}).PlanarOverridden);
    EXPECT_FALSE(ComposeMotion(locomotion, nullptr, MotionAxisOverride{}, MotionImpulse{ .DeltaVelocity = Vec3d(9.0f, 0.0f, 0.0f) })
                     .PlanarOverridden);

    MotionAxisOverride carried;
    carried.HasPlanar = true;
    carried.PlanarVelocity = Vec3d(0.0f, 0.0f, 0.0f);
    EXPECT_TRUE(ComposeMotion(locomotion, nullptr, carried, MotionImpulse{}).PlanarOverridden);
}

TEST(MotionCompositionTest, AModeSaysWhetherTheMotorMaySnapToTheGround)
{
    const auto snaps = [](const LocomotionOutput& locomotion) {
        return ComposeMotion(locomotion, nullptr, MotionAxisOverride{}, MotionImpulse{}).AllowGroundSnap;
    };
    EXPECT_TRUE(snaps(LocomotionOutput{}));
    EXPECT_FALSE(snaps(LocomotionOutput{ .AllowGroundSnap = false }));
}

TEST(MotionCompositionTest, SystemConsumesTransientContributionsOnce)
{
    World world;
    world.RegisterComponent<LocomotionOutput>();
    world.RegisterComponent<MotionAxisOverride>();
    world.RegisterComponent<MotionImpulse>();
    world.RegisterComponent<MotionRequest>();
    world.RegisterComponent<SupportState>();
    const EntityId entity = world.CreateEntity();
    world.AddComponent<LocomotionOutput>(entity, LocomotionOutput{ .Velocity = Vec3d(2.0f, 0.0f, 0.0f) });
    world.AddComponent<MotionAxisOverride>(entity, {});
    world.AddComponent<MotionImpulse>(entity, MotionImpulse{ .DeltaVelocity = Vec3d(1.0f, 0.0f, 0.0f) });
    world.AddComponent<MotionRequest>(entity, {});
    world.AddComponent<SupportState>(entity, {});

    MotionCompositionSystem system;
    system.Step(world);
    EXPECT_EQ(std::as_const(world).TryGet<MotionRequest>(entity)->Velocity,
              Vec3d(3.0f, 0.0f, 0.0f));
    EXPECT_EQ(std::as_const(world).TryGet<MotionImpulse>(entity)->DeltaVelocity, Vec3d::Zero());
    system.Step(world);
    EXPECT_EQ(std::as_const(world).TryGet<MotionRequest>(entity)->Velocity,
              Vec3d(2.0f, 0.0f, 0.0f));
}

TEST(FreeLocomotionTest, UsesSupportRelativeAchievedVelocity)
{
    KinematicState kinematic{ .Velocity = Vec3d(5.0f, 0.0f, 0.0f) };
    SupportState support;
    support.Kind = SupportKind::Stable;
    support.SurfaceVelocity = Vec3d(2.0f, 0.0f, 0.0f);
    MovementIntent intent{};
    ResolvedMovementTuning tuning;
    tuning.Friction = 1.0f;
    tuning.StopSpeed = 0.0f;
    tuning.Drag = 0.0f;

    const LocomotionOutput output = StepFreeLocomotion(LocomotionStepInput{
        .Motion = kinematic, .Support = support, .IntentInWorld = intent, .Tuning = tuning,
        .Fall = Gravity{ .Strength = 10.0f }, .DeltaSeconds = 0.5f });
    EXPECT_NEAR(output.Velocity.X, 1.5f, 1.0e-5f);
    EXPECT_FLOAT_EQ(output.Velocity.Y, 0.0f);
}

TEST(FreeLocomotionTest, WishSpeedCapLimitsAirAccelerationTerm)
{
    KinematicState kinematic{};
    SupportState support;
    support.Kind = SupportKind::None;
    MovementIntent intent{ .WishDir = Vec3d(1.0f, 0.0f, 0.0f) };
    ResolvedMovementTuning tuning;
    tuning.MaxSpeed = 6.0f;
    tuning.Acceleration = 10.0f;
    tuning.Friction = 0.0f;
    tuning.WishSpeedCap = 1.0f;
    tuning.GravityScale = 0.0f;

    const LocomotionOutput output = StepFreeLocomotion(LocomotionStepInput{
        .Motion = kinematic, .Support = support, .IntentInWorld = intent, .Tuning = tuning,
        .Fall = Gravity{ .Strength = 10.0f }, .DeltaSeconds = 1.0f });
    EXPECT_NEAR(output.Velocity.X, 1.0f, 1.0e-5f);
}

TEST(FreeLocomotionTest, GravityIntegratesOnlyWhenUnsupported)
{
    KinematicState kinematic{};
    MovementIntent intent{};
    ResolvedMovementTuning tuning;
    tuning.Friction = 0.0f;
    tuning.GravityScale = 0.5f;

    SupportState unsupported;
    unsupported.Kind = SupportKind::None;
    const LocomotionOutput falling = StepFreeLocomotion(LocomotionStepInput{
        .Motion = kinematic, .Support = unsupported, .IntentInWorld = intent, .Tuning = tuning,
        .Fall = Gravity{ .Strength = 10.0f }, .DeltaSeconds = 1.0f });
    EXPECT_NEAR(falling.Velocity.Y, -5.0f, 1.0e-5f);

    SupportState stable;
    stable.Kind = SupportKind::Stable;
    const LocomotionOutput planted = StepFreeLocomotion(LocomotionStepInput{
        .Motion = kinematic, .Support = stable, .IntentInWorld = intent, .Tuning = tuning,
        .Fall = Gravity{ .Strength = 10.0f }, .DeltaSeconds = 1.0f });
    EXPECT_FLOAT_EQ(planted.Velocity.Y, 0.0f);
}

// The mode's tag is a contribution projected from the mode, never saved.
TEST(MovementModeTagTest, ARestoredModeIsTaggedWithoutATransition)
{
    ModeWorld fixture;
    const EntityId entity = fixture.WorldState.CreateEntity();
    fixture.WorldState.AddComponent<GameplayTagContainer>(entity, {});
    fixture.WorldState.AddComponent<CharacterMovement>(entity, CharacterMovement{ .Mode = fixture.Flight });
    const GameplayTagId flight = fixture.Modes->Find(fixture.Flight)->ActiveTag;

    ModeTagProjectionSystem{}.Step(fixture.WorldState);
    const GameplayTagContainer& tags = *std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(entity);
    EXPECT_EQ(tags.StackCount(flight), 1u);
    EXPECT_EQ(tags.BaselineCount(flight), 0u) << "a contribution, which a save leaves out";

    ModeTagProjectionSystem{}.Step(fixture.WorldState);
    EXPECT_EQ(tags.StackCount(flight), 1u) << "projected once, not once a pass";
}

TEST(MovementModeTagTest, AModeChangeMovesTheTag)
{
    ModeWorld fixture;
    const EntityId entity = fixture.Spawn();
    const GameplayTagId free = fixture.Modes->Find(fixture.Free)->ActiveTag;
    const GameplayTagId flight = fixture.Modes->Find(fixture.Flight)->ActiveTag;

    fixture.WorldState.TryGet<CharacterMovement>(entity)->Mode = fixture.Flight;
    ModeTagProjectionSystem{}.Step(fixture.WorldState);
    const GameplayTagContainer& tags = *std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(entity);
    EXPECT_FALSE(tags.HasExact(free));
    EXPECT_EQ(tags.StackCount(flight), 1u);
}

// Whatever a decode wrote: the authority's projection, or a bad image.
TEST(MovementModeTagTest, ADecodedContainerIsProjectedToOneStack)
{
    ModeWorld fixture;
    const GameplayTagId free = fixture.Modes->Find(fixture.Free)->ActiveTag;
    for (const std::uint16_t decoded : { std::uint16_t{ 1 }, std::uint16_t{ 2 } })
    {
        const EntityId seen = fixture.WorldState.CreateEntity();
        fixture.WorldState.AddComponent<GameplayTagContainer>(seen, {});
        fixture.WorldState.TryGet<GameplayTagContainer>(seen)->Grant(free, decoded);
        fixture.WorldState.AddComponent<CharacterMovement>(seen, CharacterMovement{ .Mode = fixture.Free });
        ModeTagProjectionSystem{}.Step(fixture.WorldState);
        EXPECT_EQ(std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(seen)->StackCount(free), 1u)
            << "decoded with " << decoded;
    }
}

TEST(MovementModeTagTest, AProjectionOverADecodeAndARollbackHoldsOnlyTheActiveModesTag)
{
    ModeWorld fixture;
    const GameplayTagId free = fixture.Modes->Find(fixture.Free)->ActiveTag;
    const GameplayTagId flight = fixture.Modes->Find(fixture.Flight)->ActiveTag;
    const EntityId predicted = fixture.Spawn();
    fixture.WorldState.TryGet<CharacterMovement>(predicted)->Mode = fixture.Flight;
    ModeTagProjectionSystem{}.Step(fixture.WorldState);
    GameplayTagContainer& tags = *fixture.WorldState.TryGet<GameplayTagContainer>(predicted);
    tags.Clear();
    tags.Grant(free);
    fixture.WorldState.TryGet<CharacterMovement>(predicted)->Mode = fixture.Free;
    ModeTagProjectionSystem{}.Step(fixture.WorldState);
    const GameplayTagContainer& after = *std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(predicted);
    EXPECT_EQ(after.StackCount(free), 1u);
    EXPECT_FALSE(after.HasExact(flight));
}

TEST(MovementModeTagTest, AStillCharacterIsNotWrittenAgain)
{
    ModeWorld fixture;
    (void)fixture.Spawn();
    fixture.WorldState.AdvanceFrame();
    const std::uint64_t settled = fixture.WorldState.CurrentFrame();
    fixture.WorldState.AdvanceFrame();
    ModeTagProjectionSystem{}.Step(fixture.WorldState);
    Query<Read<GameplayTagContainer>, Changed<GameplayTagContainer>> changed(fixture.WorldState);
    std::uint32_t written = 0;
    changed.ForEachChunk([&](auto& view) { written += view.Count(); }, settled);
    EXPECT_EQ(written, 0u);
}

// A client knows the mode only of what it predicts.
TEST(MovementModeTagTest, ACharacterThisMachineDoesNotPredictKeepsTheTagsItWasSent)
{
    ModeWorld fixture;
    fixture.WorldState.AddResource<SimulationAuthority>(SimulationAuthority{ .Authoritative = false });
    const GameplayTagId free = fixture.Modes->Find(fixture.Free)->ActiveTag;
    const GameplayTagId flight = fixture.Modes->Find(fixture.Flight)->ActiveTag;
    const EntityId proxy = fixture.WorldState.CreateEntity();
    fixture.WorldState.AddComponent<GameplayTagContainer>(proxy, {});
    fixture.WorldState.TryGet<GameplayTagContainer>(proxy)->Grant(flight);
    fixture.WorldState.AddComponent<CharacterMovement>(proxy, CharacterMovement{ .Mode = fixture.Free });
    const EntityId pawn = fixture.WorldState.CreateEntity();
    fixture.WorldState.AddComponent<GameplayTagContainer>(pawn, {});
    fixture.WorldState.AddComponent<CharacterMovement>(pawn, CharacterMovement{ .Mode = fixture.Free });
    fixture.WorldState.AddResource<PredictedSimulation>(PredictedSimulation{ .Entity = pawn, .CommandTickOffset = 0 });
    ModeTagProjectionSystem{}.Step(fixture.WorldState);
    const GameplayTagContainer& sent = *std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(proxy);
    EXPECT_EQ(sent.StackCount(flight), 1u);
    EXPECT_FALSE(sent.HasExact(free));
    EXPECT_EQ(std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(pawn)->StackCount(free), 1u)
        << "what it predicts, it projects";
}

TEST(MovementModeTagTest, AModesTagIsProjectedAndItsRequestTagIsNot)
{
    ModeWorld fixture;
    const LocomotionModeEntry& flight = *fixture.Modes->Find(fixture.Flight);
    EXPECT_FALSE(fixture.Tags->ProjectedBy(flight.ActiveTag).empty());
    EXPECT_TRUE(fixture.Tags->ProjectedBy(flight.RequestTag).empty()) << "a request is an authored mailbox";
}

// Consumed whole even where content authored it, or it would request the mode every tick.
TEST(MovementModeTagTest, AnAuthoredModeRequestIsConsumedOnce)
{
    ModeWorld fixture;
    const EntityId entity = fixture.Spawn();
    const GameplayTagId request = fixture.Modes->Find(fixture.Flight)->RequestTag;
    ASSERT_TRUE(request.IsValid());
    fixture.WorldState.TryGet<GameplayTagContainer>(entity)->GrantBaseline(request);

    ModeRequestCollectionSystem{}.Step(fixture.WorldState);
    EXPECT_FALSE(std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(entity)->HasExact(request));
    EXPECT_TRUE(std::as_const(fixture.WorldState).TryGet<ModeTransitionRequest>(entity)->Pending);
}

TEST(MovementModeTagTest, GroundedIsAContribution)
{
    ModeWorld fixture;
    fixture.WorldState.RegisterComponent<SupportState>();
    const MovementTags& movementTags =
        fixture.WorldState.AddResource<MovementTags>(RegisterMovementTags(*fixture.Tags));
    const EntityId entity = fixture.Spawn();
    fixture.WorldState.TryGet<SupportState>(entity)->Kind = SupportKind::Stable;

    SupportTagProjectionSystem{}.Step(fixture.WorldState);
    const GameplayTagContainer& tags = *std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(entity);
    EXPECT_TRUE(tags.HasExact(movementTags.Grounded));
    EXPECT_EQ(tags.BaselineCount(movementTags.Grounded), 0u);
    EXPECT_FALSE(fixture.Tags->ProjectedBy(movementTags.Grounded).empty());

    fixture.WorldState.TryGet<SupportState>(entity)->Kind = SupportKind::None;
    SupportTagProjectionSystem{}.Step(fixture.WorldState);
    EXPECT_FALSE(std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(entity)->HasExact(movementTags.Grounded))
        << "airborne";
}

namespace
{
    void Fill(GameplayTagRegistry& registry, GameplayTagContainer& tags, std::uint8_t count)
    {
        for (std::uint8_t i = 0; i < count; ++i)
            (void)tags.GrantBaseline(*registry.RegisterTag("Fill.T" + std::to_string(i)));
    }

    int ChangedTagChunks(World& world)
    {
        int changed = 0;
        Query<Changed<GameplayTagContainer>> query(world);
        query.ForEachChunk([&](auto&) { ++changed; }, world.CurrentFrame() - 1);
        return changed;
    }
}

TEST(MovementModeTagTest, AFullContainerRefusesTheModesTagCountsItAndLeavesTheContainerAlone)
{
    ModeWorld fixture;
    const EntityId entity = fixture.WorldState.CreateEntity();
    GameplayTagContainer full{};
    Fill(*fixture.Tags, full, GameplayTagContainer::Capacity);
    fixture.WorldState.AddComponent<GameplayTagContainer>(entity, full);
    fixture.WorldState.AddComponent<CharacterMovement>(entity, CharacterMovement{ .Mode = fixture.Flight });
    const GameplayTagId flight = fixture.Modes->Find(fixture.Flight)->ActiveTag;

    ModeTagProjectionSystem{}.Step(fixture.WorldState);
    EXPECT_FALSE(std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(entity)->HasExact(flight));
    ASSERT_TRUE(fixture.WorldState.HasResource<GameplayTagOverflow>());
    EXPECT_EQ(fixture.WorldState.GetResource<GameplayTagOverflow>().Refused, 1u);
    EXPECT_EQ(fixture.WorldState.GetResource<GameplayTagOverflow>().FirstTag, flight);

    fixture.WorldState.AdvanceFrame();
    ModeTagProjectionSystem{}.Step(fixture.WorldState);
    EXPECT_EQ(ChangedTagChunks(fixture.WorldState), 0) << "a refusal writes nothing";
    EXPECT_EQ(fixture.WorldState.GetResource<GameplayTagOverflow>().Refused, 2u) << "refused again, and counted";

    (void)fixture.WorldState.TryGet<GameplayTagContainer>(entity)->RevokeBaseline(fixture.Tags->FindTag("Fill.T0"));
    ModeTagProjectionSystem{}.Step(fixture.WorldState);
    EXPECT_EQ(std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(entity)->StackCount(flight), 1u);
}

TEST(MovementModeTagTest, AModeChangeOnAFullContainerGivesTheOldModesPlaceToTheNew)
{
    ModeWorld fixture;
    const EntityId entity = fixture.Spawn();
    Fill(*fixture.Tags, *fixture.WorldState.TryGet<GameplayTagContainer>(entity), GameplayTagContainer::Capacity - 1);
    const GameplayTagId free = fixture.Modes->Find(fixture.Free)->ActiveTag;
    const GameplayTagId flight = fixture.Modes->Find(fixture.Flight)->ActiveTag;
    ASSERT_EQ(std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(entity)->Size(),
              GameplayTagContainer::Capacity);

    fixture.WorldState.TryGet<CharacterMovement>(entity)->Mode = fixture.Flight;
    ModeTagProjectionSystem{}.Step(fixture.WorldState);
    const GameplayTagContainer& tags = *std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(entity);
    EXPECT_FALSE(tags.HasExact(free));
    EXPECT_EQ(tags.StackCount(flight), 1u);
    EXPECT_FALSE(fixture.WorldState.HasResource<GameplayTagOverflow>());
}

TEST(MovementModeTagTest, AFullContainerRefusesGroundedCountsItAndLeavesTheContainerAlone)
{
    ModeWorld fixture;
    fixture.WorldState.RegisterComponent<SupportState>();
    const MovementTags& movementTags =
        fixture.WorldState.AddResource<MovementTags>(RegisterMovementTags(*fixture.Tags));
    const EntityId entity = fixture.WorldState.CreateEntity();
    GameplayTagContainer full{};
    Fill(*fixture.Tags, full, GameplayTagContainer::Capacity);
    fixture.WorldState.AddComponent<GameplayTagContainer>(entity, full);
    fixture.WorldState.AddComponent<SupportState>(entity, SupportState{});
    fixture.WorldState.TryGet<SupportState>(entity)->Kind = SupportKind::Stable;

    SupportTagProjectionSystem{}.Step(fixture.WorldState);
    EXPECT_FALSE(std::as_const(fixture.WorldState).TryGet<GameplayTagContainer>(entity)->HasExact(movementTags.Grounded));
    ASSERT_TRUE(fixture.WorldState.HasResource<GameplayTagOverflow>());
    EXPECT_EQ(fixture.WorldState.GetResource<GameplayTagOverflow>().FirstTag, movementTags.Grounded);

    fixture.WorldState.AdvanceFrame();
    SupportTagProjectionSystem{}.Step(fixture.WorldState);
    EXPECT_EQ(ChangedTagChunks(fixture.WorldState), 0) << "a refusal writes nothing";
    EXPECT_EQ(fixture.WorldState.GetResource<GameplayTagOverflow>().Refused, 2u);
}
