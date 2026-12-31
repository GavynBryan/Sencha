// A look, a wish and a facing are measured in the character's gravity frame: on a wall the same input gives the same
// run, the same aim and the same pose as on the floor, in the character's own axes
// (docs/gameplay/movement.md, "Standing along one's own up").

#include "../support/AngleBetween.h"
#include "../support/TurnedUps.h"

#include <abilities/AbilityKit.h>
#include <anim/AnimFactProviders.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <assets/data/DataAssetCache.h>
#include <carry/CarryHold.h>
#include <controller/Aim.h>
#include <controller/AimOrigin.h>
#include <controller/ControllerRegistration.h>
#include <controller/LookIntegrationSystem.h>
#include <controller/LookOrientation.h>
#include <core/config/EngineConfig.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/WorldComponentSchema.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <input/InputActionResolveSystem.h>
#include <input/InputActionSource.h>
#include <input/InputActionState.h>
#include <input/InputRegistration.h>
#include <math/Angle.h>
#include <math/geometry/3d/RigidMapping.h>
#include <movement/IntentInWorld.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementAnimFacts.h>
#include <movement/MovementIntent.h>
#include <movement/MovementRegistration.h>
#include <movement/MovementTags.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <pawn/MovementInputBinding.h>
#include <pawn/OrbitCameraSystem.h>
#include <pawn/OrbitSteeringSystem.h>
#include <pawn/PawnSteeringSystem.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/GravityFrame.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace
{
constexpr InputActionId kLook{ 1 };
constexpr InputActionId kMove{ 2 };
constexpr InputActionId kJump{ 3 };
constexpr float kHalfHeight = 0.9f;
// A landing capsule keeps another share of the backend's millimetre of collision tolerance on an odd up.
constexpr float kSameRun = 0.0015f;
constexpr float kSameTurn = 1.0e-5f;

std::vector<TurnedUp> StoredFrames()
{
    std::vector<TurnedUp> frames = TurnsOntoAnything();
    frames.push_back({ "turned about up alone", TurnedByDegrees(0.0f, 63.0f, 0.0f) });
    for (TurnedUp& frame : frames)
        frame.Rotation = *CanonicalGravityFrame(frame.Rotation);
    return frames;
}

WorldComponentSchema EngineSchema()
{
    WorldComponentSchema schema;
    RegisterEngineRuntimeComponents(schema);
    schema.Seal();
    return schema;
}

// A world of engine components with characters in it and nothing running.
struct StillWorld
{
    StillWorld() { RegisterMovement(Entities); }

    EntityId Character(const Quatf& frame, const Quatf& bodyInFrame = Quatf::Identity())
    {
        const GravityFrame stands{ frame };
        const Transform3f pose{ Vec3d(1.0f, 2.0f, 3.0f), FrameToWorld(stands, bodyInFrame), Vec3d::One() };
        const EntityId character = Entities.CreateEntity();
        Entities.AddComponent<LocalTransform>(character, LocalTransform{ pose });
        Entities.AddComponent<WorldTransform>(character, WorldTransform{ pose });
        Entities.AddComponent<CharacterMovement>(
            character, CharacterMovement{ .Mode = Entities.GetResource<LocomotionModeRegistry>().FreeMode() });
        EXPECT_TRUE(SetGravityFrame(Entities, character, frame, { "test" }));
        return character;
    }

    WorldComponentSchema Schema = EngineSchema();
    RuntimeWorld Runtime{ Schema };
    World& Entities = Runtime.Entities();
};
} // namespace

TEST(LookInFrame, AnAimPointsWhereTheFrameTurnsTheOneOnTheFloor)
{
    StillWorld world;
    const Vec3d eye(0.2f, 0.7f, -0.1f);
    const EntityId floor = world.Character(Quatf::Identity());
    world.Entities.AddComponent<LookOrientation>(floor, LookOrientation{});
    world.Entities.AddComponent<AimOrigin>(floor, AimOrigin{ .Offset = eye });
    for (const TurnedUp& frame : StoredFrames())
    {
        SCOPED_TRACE(frame.Name);
        const EntityId turned = world.Character(frame.Rotation);
        world.Entities.AddComponent<LookOrientation>(turned, LookOrientation{});
        world.Entities.AddComponent<AimOrigin>(turned, AimOrigin{ .Offset = eye });
        const Vec3d at = std::as_const(world.Entities).TryGet<WorldTransform>(floor)->Value.Position;
        for (float yaw = -7.0f; yaw < 7.0f; yaw += 0.5f)
            for (float pitch = -1.5f; pitch <= 1.5f; pitch += 0.25f)
            {
                for (const EntityId aimer : { floor, turned })
                    *world.Entities.TryGet<LookOrientation>(aimer) = { .Yaw = yaw, .Pitch = pitch };
                const Aim onTheFloor = AimOf(world.Entities, floor);
                const Aim aim = AimOf(world.Entities, turned);
                EXPECT_LT((aim.Direction - frame.Rotation.RotateVector(onTheFloor.Direction)).Magnitude(), kSameTurn);
                EXPECT_LT((aim.Origin - at - frame.Rotation.RotateVector(onTheFloor.Origin - at)).Magnitude(), kSameTurn);
            }
    }
}

TEST(LookInFrame, ABodyWithNoLookLooksLevelAlongTheWayItFacesInItsFrame)
{
    StillWorld world;
    for (const TurnedUp& frame : StoredFrames())
        for (const float yaw : { -2.4f, 0.0f, 0.7f })
        {
            const EntityId body = world.Character(frame.Rotation, Quatf::FromAxisAngle(Vec3d::Up(), yaw));
            EXPECT_NEAR(LookOf(world.Entities, body).Yaw, yaw, kSameTurn) << frame.Name;
            EXPECT_EQ(LookOf(world.Entities, body).Pitch, 0.0f);
        }
}

TEST(LookInFrame, AFrameThatTurnsNothingGivesBackTheSameBits)
{
    const GravityFrame none;
    const Quatf odd = TurnedByDegrees(12.0f, -77.0f, 31.0f);
    const Vec3d way(0.3f, -0.0f, -1.7f);
    EXPECT_EQ(FrameToWorld(none, odd), odd);
    EXPECT_EQ(WorldToFrame(none, odd), odd);
    EXPECT_EQ(TurnInFrame(none, odd), odd);
    EXPECT_EQ(FrameToWorld(none, way), way);
    EXPECT_TRUE(std::signbit(FrameToWorld(none, way).Y));
    EXPECT_TRUE(std::signbit(WorldToFrame(none, way).Y));
    EXPECT_EQ(StandingRotation(none, 0.7f), Quatf::FromAxisAngle(Vec3d::Up(), 0.7f));
    EXPECT_EQ(StandingYaw(none, odd), YawOfRotation(odd));
}

TEST(LookInFrame, WhatGoesIntoAFrameComesOutOfItAsItWas)
{
    StillWorld world;
    const Quatf odd = TurnedByDegrees(12.0f, -77.0f, 31.0f);
    const Vec3d way(0.3f, 0.2f, -0.7f);
    for (const TurnedUp& turn : StoredFrames())
    {
        SCOPED_TRACE(turn.Name);
        const GravityFrame frame{ turn.Rotation };
        EXPECT_LT((WorldToFrame(frame, FrameToWorld(frame, way)) - way).Magnitude(), 1.0e-6f);
        EXPECT_LT(AngleBetween(WorldToFrame(frame, FrameToWorld(frame, odd)), odd), 1.0e-5f);
        // Turned in the frame and then taken out of it, as turned in the world.
        const Vec3d turnedInside = FrameToWorld(frame, TurnInFrame(frame, odd).RotateVector(way));
        EXPECT_LT((turnedInside - odd.RotateVector(FrameToWorld(frame, way))).Magnitude(), 1.0e-6f);
        const EntityId character = world.Character(turn.Rotation);
        const MovementIntent wish{ .WishDir = way };
        const Vec3d inWorld = IntentInWorld(world.Entities, character, wish).WishDir;
        EXPECT_LT((WorldToFrame(frame, inWorld) - way).Magnitude(), 1.0e-6f);
    }
}

TEST(LookInFrame, AFrameTurnedAboutUpTurnsTheWishAndTheLookTogether)
{
    StillWorld world;
    const float turned = ToRadians(63.0f);
    const EntityId character = world.Character(Quatf::FromAxisAngle(Vec3d::Up(), turned));
    world.Entities.AddComponent<LookOrientation>(character, LookOrientation{ .Yaw = 0.4f });
    const Vec3d ahead = Quatf::FromAxisAngle(Vec3d::Up(), 0.4f).RotateVector(Vec3d::Forward());
    const Vec3d expected = Quatf::FromAxisAngle(Vec3d::Up(), 0.4f + turned).RotateVector(Vec3d::Forward());
    EXPECT_LT((AimOf(world.Entities, character).Direction - expected).Magnitude(), kSameTurn);
    EXPECT_LT((IntentInWorld(world.Entities, character, { .WishDir = ahead }).WishDir - expected).Magnitude(), kSameTurn);
}

// A hold is measured in its carrier's frame, so its heading is the look as it is stored, or the body's own turn.
TEST(LookInFrame, ACarriersHeadingIsMeasuredInItsFrame)
{
    for (const TurnedUp& turn : StoredFrames())
    {
        SCOPED_TRACE(turn.Name);
        StillWorld world;
        const EntityId carrier = world.Character(turn.Rotation, Quatf::FromAxisAngle(Vec3d::Up(), 0.7f));
        const GravityFrame frame = GravityFrameOf(world.Entities, carrier);
        EXPECT_NEAR(CarrierYaw(world.Entities, carrier, frame), 0.7f, kSameTurn) << "with no look";

        world.Entities.AddComponent<LookOrientation>(carrier, LookOrientation{ .Yaw = 0.4f, .Pitch = 0.3f });
        const auto headingAt = [&](float pitch) {
            world.Entities.TryGet<LookOrientation>(carrier)->Pitch = pitch;
            return CarryHeadingOf(world.Entities, carrier, frame, AimOf(world.Entities, carrier));
        };
        EXPECT_EQ(headingAt(0.3f).Yaw, 0.4f);
        EXPECT_NEAR(headingAt(0.3f).Pitch, 0.3f, kSameTurn);
        EXPECT_NEAR(headingAt(1.5f).Pitch, ToRadians(70.0f), kSameTurn) << "above its own horizon";
        EXPECT_NEAR(headingAt(-1.5f).Pitch, ToRadians(-45.0f), kSameTurn);
    }
}

TEST(LookInFrame, TurningGravityTurnsTheBodyWithIt)
{
    StillWorld world;
    const Quatf facing = Quatf::FromAxisAngle(Vec3d::Up(), 0.8f);
    const EntityId body = world.Character(Quatf::Identity(), facing);
    const auto rotation = [&](EntityId entity) {
        return std::as_const(world.Entities).TryGet<LocalTransform>(entity)->Value.Rotation;
    };
    std::vector<TurnedUp> turns = StoredFrames();
    turns.push_back({ "back onto the floor", Quatf::Identity() });
    for (const TurnedUp& turn : turns)
    {
        SCOPED_TRACE(turn.Name);
        const Vec3d place = std::as_const(world.Entities).TryGet<LocalTransform>(body)->Value.Position;
        ASSERT_TRUE(SetGravityAndTurnBody(world.Entities, body, turn.Rotation, { "test" }));
        EXPECT_LT(AngleBetween(rotation(body), turn.Rotation * facing), 1.0e-5f);
        EXPECT_EQ(std::as_const(world.Entities).TryGet<LocalTransform>(body)->Value.Position, place);
    }
    // The same frame again turns no bit of it.
    const Quatf before = rotation(body);
    ASSERT_TRUE(SetGravityAndTurnBody(world.Entities, body, Quatf::Identity(), { "test" }));
    EXPECT_EQ(rotation(body), before);

    const EntityId child = world.Character(Quatf::Identity(), facing);
    world.Entities.AddComponent<Parent>(child, Parent{ body });
    ASSERT_TRUE(SetGravityAndTurnBody(world.Entities, child, turns.front().Rotation, { "test" }));
    EXPECT_EQ(rotation(child), facing) << "its parent places it";

    const EntityId without = world.Entities.CreateEntity();
    world.Entities.AddComponent<LocalTransform>(without, LocalTransform{});
    EXPECT_FALSE(SetGravityAndTurnBody(world.Entities, without, turns.front().Rotation, { "test" }));
}

TEST(LookInFrame, AnimationFactsAreTheSameOnAWallAsOnTheFloor)
{
    StillWorld world;
    AnimFactProviders& providers = world.Entities.HasResource<AnimFactProviders>()
        ? world.Entities.GetResource<AnimFactProviders>()
        : world.Entities.AddResource<AnimFactProviders>();
    if (providers.IndexOf("Speed") < 0)
    {
        ASSERT_TRUE(BindMovementAnimFacts(providers));
    }
    const auto read = [&](EntityId body, std::string_view slot) {
        const AnimFactProvider& provider = providers.At(providers.IndexOf(slot));
        std::uint32_t out = 0;
        EXPECT_TRUE(provider.Read(std::as_const(world.Entities), body, provider.Context, out));
        return AnimFactToFloat(out);
    };
    const Quatf facing = Quatf::FromAxisAngle(Vec3d::Up(), -0.6f);
    const Vec3d velocity(3.0f, -9.0f, -4.0f);
    const EntityId floor = world.Character(Quatf::Identity(), facing);
    world.Entities.TryGet<KinematicState>(floor)->Velocity = velocity;
    ASSERT_NEAR(read(floor, "Speed"), 5.0f, 1.0e-5f);
    ASSERT_EQ(read(floor, "VerticalSpeed"), -9.0f);
    for (const TurnedUp& frame : StoredFrames())
    {
        SCOPED_TRACE(frame.Name);
        const EntityId body = world.Character(frame.Rotation, facing);
        world.Entities.TryGet<KinematicState>(body)->Velocity = frame.Rotation.RotateVector(velocity);
        for (const char* slot : { "Speed", "VerticalSpeed", "MoveForward", "MoveRight" })
            EXPECT_NEAR(read(body, slot), read(floor, slot), 1.0e-5f) << slot;
    }
}

namespace
{
// What the player's devices resolved to on the tick, put in after the engine has resolved a mapping this has none of.
struct ScriptedInput
{
    Vec2d Look;
    Vec2d Move;
    bool Jump = false;

    static void Order(SystemOrder& order)
    {
        order.After<InputActionResolveSystem>();
        order.BeforeIfPresent<LookIntegrationSystem, PawnSteeringSystem, OrbitSteeringSystem>();
    }

    void FixedLogic(FixedLogicContext& ctx)
    {
        const std::span<InputActionValue> actions =
            ctx.Entities.GetResource<InputActionState>().BeginTick(ctx.Time.TickIndex);
        actions[0] = { static_cast<float>(Look.X), static_cast<float>(Look.Y), InputActionFlags::None };
        actions[1] = { static_cast<float>(Move.X), static_cast<float>(Move.Y), InputActionFlags::Held };
        actions[2] = { Jump ? 1.0f : 0.0f, 0.0f, Jump ? InputActionFlags::Fired : InputActionFlags::None };
    }
};

enum class Steering
{
    ByLook,
    ByOrbit,
};

// One player's character from its input to its pose, through the systems a game registers, over a wide floor turned
// with its gravity.
class SteeredRun
{
public:
    SteeredRun(const Quatf& turn, Steering steering)
        : Turn{ turn }
        , By(steering)
        , Schema(EngineSchema())
        , Runtime(Schema)
        , Entities(Runtime.Entities())
    {
        RegisterMovement(Entities);
        Entities.AddResource<InputActionState>().Configure(3);
        Entities.AddResource<LookInputBinding>().Look = kLook;
        Entities.SetResource(MovementInputBinding{ .Move = kMove, .Jump = kJump });
        Entities.SetResource(OrbitCameraState{});
        RegisterPhysics(Schedule);
        RegisterInputSystems(Schedule, DataAssets, Logging);
        RegisterControllerSystems(Schedule);
        RegisterAbilityKitSystems(Schedule);
        RegisterMovementSystems(Schedule, DataAssets);
        if (steering == Steering::ByLook)
            RegisterPawnSteering(Schedule, Logging.GetLogger<PawnSteeringSystem>());
        else
            RegisterOrbitSteering(Schedule, Logging.GetLogger<OrbitSteeringSystem>());
        Schedule.Register<ScriptedInput>();
        Schedule.Init();

        BodyDesc floor;
        floor.Shape = CollisionShape::MakeBox(Vec3d(40.0f, 0.5f, 40.0f));
        floor.Position = turn.RotateVector(Vec3d(0.0f, -0.5f, 0.0f));
        floor.Rotation = turn;
        floor.Motion = BodyMotion::Static;
        floor.Layer = CollisionLayer::Static;
        (void)Schedule.Get<PhysicsStepSystem>()->GetSimulation().AddBody(floor);

        const Transform3f pose{ turn.RotateVector(Vec3d(0.0f, kHalfHeight + 0.05f, 0.0f)), Quatf::Identity(), Vec3d::One() };
        Pawn = Entities.CreateEntity();
        Entities.AddComponent<LocalTransform>(Pawn, LocalTransform{ pose });
        Entities.AddComponent<WorldTransform>(Pawn, WorldTransform{ pose });
        Entities.AddComponent<CharacterController>(Pawn, CharacterController{});
        Entities.AddComponent<CharacterMovement>(
            Pawn, CharacterMovement{ .Mode = Entities.GetResource<LocomotionModeRegistry>().FreeMode() });
        GameplayTagContainer tags;
        tags.Grant(Entities.GetResource<MovementTags>().Controlled);
        Entities.AddComponent<GameplayTagContainer>(Pawn, tags);
        Entities.AddComponent<InputActionSourceRef>(Pawn, InputActionSourceRef{});
        if (steering == Steering::ByLook)
        {
            Entities.AddComponent<LookOrientation>(Pawn, LookOrientation{});
            Entities.AddComponent<LocalLookControl>(Pawn, LocalLookControl{});
            Entities.AddComponent<AimFacing>(Pawn, AimFacing{});
        }
        EXPECT_TRUE(SetGravityAndTurnBody(Entities, Pawn, turn, { "test" }));
    }

    SteeredRun(const SteeredRun&) = delete;
    SteeredRun& operator=(const SteeredRun&) = delete;
    ~SteeredRun() { Schedule.Shutdown(); }

    void Tick(const Vec2d& look, const Vec2d& move, bool jump)
    {
        const FixedSimTime time = Loop.GetSimulationClock().BeginFixedTick();
        *Schedule.Get<ScriptedInput>() = { .Look = look, .Move = move, .Jump = jump };
        if (By == Steering::ByOrbit)
            Entities.GetResource<OrbitCameraState>().Yaw -= static_cast<float>(look.X);
        const FrameZoneView& zones = Runtime.BuildFrameView();
        FixedLogicContext logic{ .Config = Config, .Runtime = Loop, .Time = time, .Entities = Entities,
                                 .Partitions = zones.Logic };
        Schedule.RunFixedLogic(logic);
        PhysicsContext physics{ Config, Loop, time, Entities, zones.Physics, &zones.Logic };
        Schedule.RunPhysics(physics);
        Runtime.EndFrameView();
        Loop.GetSimulationClock().EndFixedTick();
    }

    // All of it in the character's own axes.
    struct Moment
    {
        Vec3d Position;
        Vec3d Velocity;
        Vec3d Aimed;
        Quatf Body;
        SupportKind Support = SupportKind::None;
    };

    [[nodiscard]] Moment Now() const
    {
        const World& reader = Entities;
        const Transform3f& pose = reader.TryGet<LocalTransform>(Pawn)->Value;
        return { .Position = WorldToFrame(Turn, pose.Position),
                 .Velocity = WorldToFrame(Turn, reader.TryGet<KinematicState>(Pawn)->Velocity),
                 .Aimed = WorldToFrame(Turn, AimOf(reader, Pawn).Direction),
                 .Body = WorldToFrame(Turn, pose.Rotation),
                 .Support = reader.TryGet<SupportState>(Pawn)->Kind };
    }

private:
    GravityFrame Turn;
    Steering By;
    WorldComponentSchema Schema;
    RuntimeWorld Runtime;
    EngineConfig Config;
    RuntimeFrameLoop Loop;
    DataAssetCache DataAssets;
    LoggingProvider Logging;
    EngineSchedule Schedule;
    World& Entities;
    EntityId Pawn;
};

// Stands, runs forwards while it turns, strafes, jumps, looks up and down, and stops.
std::vector<SteeredRun::Moment> RunSteered(const Quatf& turn, Steering steering)
{
    SteeredRun run(turn, steering);
    std::vector<SteeredRun::Moment> moments;
    for (int tick = 0; tick < 240; ++tick)
    {
        const bool turns = tick >= 40 && tick < 160;
        const Vec2d look(turns ? 0.02 : 0.0, turns ? 0.01 * std::cos(0.1 * tick) : 0.0);
        const Vec2d move = tick < 30 || tick >= 200 ? Vec2d(0.0, 0.0) : tick < 120 ? Vec2d(0.0, 1.0) : Vec2d(-0.8, 0.6);
        run.Tick(look, move, tick == 100);
        moments.push_back(run.Now());
    }
    return moments;
}

void ExpectTheSameRunOnEveryUp(Steering steering)
{
    const std::vector<SteeredRun::Moment> floor = RunSteered(Quatf::Identity(), steering);
    ASSERT_GT((floor[95].Position - floor[30].Position).Magnitude(), 2.0f) << "it runs";
    ASSERT_GT(floor[110].Position.Y, floor[95].Position.Y + 0.3f) << "it jumps";
    ASSERT_EQ(floor.back().Support, SupportKind::Stable);
    ASSERT_GT(AngleBetween(floor[190].Body, floor[35].Body), 0.5f) << "it turns";
    for (const TurnedUp& frame : StoredFrames())
    {
        SCOPED_TRACE(frame.Name);
        const std::vector<SteeredRun::Moment> turned = RunSteered(frame.Rotation, steering);
        float apart = 0.0f;
        float aimedApart = 0.0f;
        float facedApart = 0.0f;
        int supportedOtherwise = 0;
        for (std::size_t tick = 0; tick < floor.size(); ++tick)
        {
            apart = std::max(apart, (turned[tick].Position - floor[tick].Position).Magnitude());
            aimedApart = std::max(aimedApart, (turned[tick].Aimed - floor[tick].Aimed).Magnitude());
            facedApart = std::max(facedApart, AngleBetween(turned[tick].Body, floor[tick].Body));
            supportedOtherwise += turned[tick].Support != floor[tick].Support ? 1 : 0;
        }
        EXPECT_LE(apart, kSameRun);
        EXPECT_LE(aimedApart, 1.0e-4f);
        EXPECT_LE(facedApart, 1.0e-4f);
        EXPECT_EQ(supportedOtherwise, 0);
    }
}
} // namespace

TEST(LookInFrame, TheSameInputRunsAimsAndFacesOnAWallAsOnTheFloor)
{
    ExpectTheSameRunOnEveryUp(Steering::ByLook);
}

TEST(LookInFrame, SteeredByAnOrbitCameraItRunsAndFacesOnAWallAsOnTheFloor)
{
    ExpectTheSameRunOnEveryUp(Steering::ByOrbit);
}
