// A character whose gravity frame turns its up onto a wall falls to that wall, stands, walks, jumps, lands and
// stops there as on the floor (docs/physics/rigid-bodies.md, "An entity's own gravity").

#include "../support/FarPlaces.h"
#include "../support/TurnedUps.h"

#include <abilities/AbilityKit.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <assets/data/DataAssetCache.h>
#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/WorldComponentSchema.h>
#include <movement/CharacterTickStep.h>
#include <movement/IntentInWorld.h>
#include <movement/HeldMotionStep.h>
#include <movement/LocomotionMode.h>
#include <movement/LocomotionStep.h>
#include <movement/MovementIntent.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterCrouch.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/HeldMotion.h>
#include <movement/components/MotionChannels.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/ActorTime.h>
#include <time/ActorTimeLeases.h>
#include <world/GravityFrame.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <string>
#include <vector>

namespace
{
constexpr float kHalfHeight = 0.9f;
// Rounding decides how much of the backend's millimetre of collision tolerance a landing capsule is left with.
constexpr float kSameRun = 0.0015f;

struct Slab
{
    Vec3d Centre;
    Vec3d HalfExtents;
};

TurnedUp Stored(const TurnedUp& turn)
{
    return { turn.Name, *CanonicalGravityFrame(turn.Rotation) };
}

std::vector<TurnedUp> FramesOntoAnything()
{
    std::vector<TurnedUp> frames = TurnsOntoAnything();
    std::ranges::transform(frames, frames.begin(), Stored);
    return frames;
}

// One character run through the fixed tick a game registers, in a place given by a turn and an origin.
class CharacterRun
{
public:
    CharacterRun(const std::vector<Slab>& slabs, const Quatf& turn, const Vec3d& origin, const Vec3d& start)
        : PlaceTurn(turn)
        , Origin(origin)
        , Runtime(Sealed(Schema))
        , Entities(Runtime.Entities())
    {
        RegisterMovement(Entities);
        RegisterPhysics(Schedule);
        RegisterAbilityKitSystems(Schedule);
        RegisterMovementSystems(Schedule, DataAssets);
        Schedule.Init();
        for (const Slab& slab : slabs)
        {
            BodyDesc body;
            body.Shape = CollisionShape::MakeBox(slab.HalfExtents);
            body.Position = Placed(slab.Centre);
            body.Rotation = turn;
            body.Motion = BodyMotion::Static;
            body.Layer = CollisionLayer::Static;
            (void)Schedule.Get<PhysicsStepSystem>()->GetSimulation().AddBody(body);
        }
        Transform3f pose = Transform3f::Identity();
        pose.Position = Placed(start);
        Character = Entities.CreateEntity();
        Entities.AddComponent<LocalTransform>(Character, LocalTransform{ pose });
        Entities.AddComponent<WorldTransform>(Character, WorldTransform{ pose });
        Entities.AddComponent<CharacterController>(Character, CharacterController{});
        Entities.AddComponent<CharacterMovement>(
            Character, CharacterMovement{ .Mode = Entities.GetResource<LocomotionModeRegistry>().FreeMode() });
    }

    CharacterRun(const CharacterRun&) = delete;
    CharacterRun& operator=(const CharacterRun&) = delete;
    ~CharacterRun() { Schedule.Shutdown(); }

    void Stand(const Quatf& frame) { EXPECT_TRUE(SetGravityFrame(Entities, Character, frame, { "test" })); }

    void Tick(const MovementIntent& intent)
    {
        *Entities.TryGet<MovementIntent>(Character) = intent;
        const FrameZoneView& zones = Runtime.BuildFrameView();
        const FixedSimTime time = Loop.GetSimulationClock().BeginFixedTick();
        FixedLogicContext logic{ .Config = Config, .Runtime = Loop, .Time = time, .Entities = Entities,
                                 .Partitions = zones.Logic };
        Schedule.RunFixedLogic(logic);
        PhysicsContext physics{ Config, Loop, time, Entities, zones.Physics, &zones.Logic };
        Schedule.RunPhysics(physics);
        Runtime.EndFrameView();
        Loop.GetSimulationClock().EndFixedTick();
    }

    [[nodiscard]] Vec3d Position() const { return Read<LocalTransform>().Value.Position; }
    [[nodiscard]] Vec3d Velocity() const { return Read<KinematicState>().Velocity; }
    [[nodiscard]] SupportKind Support() const { return Read<SupportState>().Kind; }
    [[nodiscard]] CharacterMoverPool& Movers() { return Schedule.Get<PhysicsStepSystem>()->GetCharacterMovers(); }
    // Where the top of its capsule is from its middle, as a query meets it.
    [[nodiscard]] Vec3d CapsuleUp()
    {
        const PhysicsWorld& physics = Schedule.Get<PhysicsStepSystem>()->GetSimulation();
        return physics.GetBodyTransform(Movers().BodyOf(Entities, Character)).Rotation.RotateVector(Vec3d::Up());
    }
    [[nodiscard]] float Height() const { return Read<CharacterController>().Height; }

    // From the origin, in the turn's own axes.
    [[nodiscard]] Vec3d LocalPosition() const { return PlaceTurn.Conjugate().RotateVector(Position() - Origin); }
    [[nodiscard]] Vec3d LocalVelocity() const { return PlaceTurn.Conjugate().RotateVector(Velocity()); }

    template <typename T>
    [[nodiscard]] const T& Read() const
    {
        const World& reader = Entities;
        return *reader.TryGet<T>(Character);
    }

private:
    static const WorldComponentSchema& Sealed(WorldComponentSchema& schema)
    {
        RegisterEngineRuntimeComponents(schema);
        schema.Seal();
        return schema;
    }

    [[nodiscard]] Vec3d Placed(const Vec3d& local) const { return Origin + PlaceTurn.RotateVector(local); }

    Quatf PlaceTurn;
    Vec3d Origin;
    WorldComponentSchema Schema;
    RuntimeWorld Runtime;
    EngineConfig Config;
    RuntimeFrameLoop Loop;
    DataAssetCache DataAssets;
    EngineSchedule Schedule;

public:
    World& Entities;
    EntityId Character;
};

struct Moment
{
    Vec3d Position;
    Vec3d Velocity;
    SupportKind Support = SupportKind::None;
};

constexpr int kWalksFrom = 80;
constexpr int kJumpsAt = 140;
constexpr int kStopsAt = 260;
constexpr int kStoppedBy = 320;
constexpr int kEnd = 380;

// Falls from two metres up, walks, jumps while it walks, lands, stops and stands.
MovementIntent ScriptAt(int tick)
{
    MovementIntent intent;
    if (tick >= kWalksFrom && tick < kStopsAt)
        intent.WishDir = Vec3d(0.8f, 0.0f, 0.6f);
    intent.Jump = tick == kJumpsAt;
    return intent;
}

const std::vector<Slab> kFloor{ { Vec3d(0.0f, -0.5f, 0.0f), Vec3d(40.0f, 0.5f, 40.0f) } };
const Vec3d kDropped(0.0f, 2.0f + kHalfHeight, 0.0f);

std::vector<Moment> RunScript(const Quatf& turn, const Vec3d& origin, std::int64_t scaleQ16 = kActorTimeOne)
{
    CharacterRun run(kFloor, turn, origin, kDropped);
    run.Stand(turn);
    if (scaleQ16 != kActorTimeOne)
    {
        run.Entities.AddComponent<ActorTimeLeases>(run.Character, ActorTimeLeases{});
        EXPECT_TRUE(AcquireActorTimeLease(*run.Entities.TryGet<ActorTimeLeases>(run.Character),
                                          LeaseOwner{ .Entity = run.Character }, scaleQ16, 0));
    }
    std::vector<Moment> moments;
    for (int tick = 0; tick < kEnd; ++tick)
    {
        run.Tick(ScriptAt(tick));
        moments.push_back({ run.LocalPosition(), run.LocalVelocity(), run.Support() });
    }
    return moments;
}

void ExpectTheWholeRun(const std::vector<Moment>& moments)
{
    EXPECT_EQ(moments.front().Support, SupportKind::None) << "it starts in the air";
    const Moment& landed = moments[kWalksFrom - 1];
    EXPECT_EQ(landed.Support, SupportKind::Stable) << "it falls to the floor of its own";
    EXPECT_NEAR(landed.Position.Y, kHalfHeight, 0.03f);
    EXPECT_NEAR(landed.Position.X, 0.0f, 0.001f);
    EXPECT_NEAR(landed.Position.Z, 0.0f, 0.001f);

    const Moment& walked = moments[kJumpsAt - 1];
    EXPECT_GT(walked.Position.X, 2.0f);
    EXPECT_NEAR(walked.Position.Z / walked.Position.X, 0.75f, 0.001f) << "it walks where it wishes";
    EXPECT_EQ(walked.Support, SupportKind::Stable);

    float highest = 0.0f;
    for (int tick = kJumpsAt; tick < kStopsAt; ++tick)
        highest = std::max(highest, moments[static_cast<std::size_t>(tick)].Position.Y);
    EXPECT_GT(highest, kHalfHeight + 1.0f) << "it jumps";

    const Moment& stopped = moments[kStoppedBy];
    for (std::size_t tick = kStoppedBy; tick < moments.size(); ++tick)
    {
        EXPECT_EQ(moments[tick].Support, SupportKind::Stable);
        EXPECT_LT((moments[tick].Position - stopped.Position).Magnitude(), 0.001f) << "tick " << tick;
    }
}

struct Apart
{
    float Metres = 0.0f;
    int SupportedOtherwise = 0;
};

Apart Between(const std::vector<Moment>& a, const std::vector<Moment>& b)
{
    Apart apart;
    for (std::size_t tick = 0; tick < a.size(); ++tick)
    {
        apart.Metres = std::max(apart.Metres, (a[tick].Position - b[tick].Position).Magnitude());
        apart.SupportedOtherwise += a[tick].Support != b[tick].Support ? 1 : 0;
    }
    return apart;
}
} // namespace

TEST(GravityFrameCharacter, ItFallsWalksJumpsLandsAndStopsOnAWallAsOnTheFloor)
{
    const std::vector<Moment> upright = RunScript(Quatf::Identity(), Vec3d::Zero());
    ExpectTheWholeRun(upright);
    for (const TurnedUp& turn : FramesOntoAnything())
    {
        SCOPED_TRACE(turn.Name);
        const std::vector<Moment> turned = RunScript(turn.Rotation, Vec3d::Zero());
        ExpectTheWholeRun(turned);
        const Apart apart = Between(turned, upright);
        EXPECT_LE(apart.Metres, kSameRun) << "in the character's own frame, over the whole run";
        EXPECT_EQ(apart.SupportedOtherwise, 0) << "ticks";
    }
}

TEST(GravityFrameCharacter, SlowedAndHastenedItDoesOnAWallWhatItDoesOnTheFloor)
{
    for (const std::int64_t scale : { kActorTimeOne / 2, 5 * kActorTimeOne / 2 })
    {
        const std::vector<Moment> upright = RunScript(Quatf::Identity(), Vec3d::Zero(), scale);
        for (const TurnedUp& turn : FramesOntoAnything())
        {
            const Apart apart = Between(RunScript(turn.Rotation, Vec3d::Zero(), scale), upright);
            EXPECT_LE(apart.Metres, kSameRun) << turn.Name << ", scale " << scale;
            EXPECT_EQ(apart.SupportedOtherwise, 0) << turn.Name << ", scale " << scale;
        }
    }
}

// A float position at 8 km resolves to about half a millimetre, so any walk drifts some centimetres over the run, on a
// wall as on the floor.
TEST(GravityFrameCharacter, EightKilometresOutItDoesTheSame)
{
    const std::vector<Moment> near = RunScript(Quatf::Identity(), Vec3d::Zero());
    for (int variant = 0; variant < 3; ++variant)
    {
        const Vec3d place = far_places::PlaceOut(8000.0f, variant);
        const float uprightApart = Between(RunScript(Quatf::Identity(), place), near).Metres;
        for (const TurnedUp& turn : FramesOntoAnything())
        {
            SCOPED_TRACE(turn.Name);
            const std::vector<Moment> far = RunScript(turn.Rotation, place);
            const Apart apart = Between(far, near);
            EXPECT_LE(apart.Metres, uprightApart + 0.002f) << "variant " << variant;
            EXPECT_EQ(apart.SupportedOtherwise, 0) << "ticks, variant " << variant;
            for (std::size_t tick = 0; tick < far.size(); ++tick)
                EXPECT_NEAR(far[tick].Position.Y, near[tick].Position.Y, 0.002f) << "along its up, tick " << tick;
        }
    }
}

// A room as a level has it: nothing in it turns, only the character does.
TEST(GravityFrameCharacter, SetOntoEachWallOfARoomItFallsThereAndSetBackItFallsToTheFloor)
{
    constexpr float kReach = 4.0f;
    const std::vector<Slab> room{
        { Vec3d(0.0f, -kReach - 0.5f, 0.0f), Vec3d(6.0f, 0.5f, 6.0f) },
        { Vec3d(0.0f, kReach + 0.5f, 0.0f), Vec3d(6.0f, 0.5f, 6.0f) },
        { Vec3d(-kReach - 0.5f, 0.0f, 0.0f), Vec3d(0.5f, 6.0f, 6.0f) },
        { Vec3d(kReach + 0.5f, 0.0f, 0.0f), Vec3d(0.5f, 6.0f, 6.0f) },
        { Vec3d(0.0f, 0.0f, -kReach - 0.5f), Vec3d(6.0f, 6.0f, 0.5f) },
        { Vec3d(0.0f, 0.0f, kReach + 0.5f), Vec3d(6.0f, 6.0f, 0.5f) },
    };
    CharacterRun run(room, Quatf::Identity(), Vec3d::Zero(), Vec3d(0.0f, -kReach + kHalfHeight, 0.0f));
    for (int tick = 0; tick < 30; ++tick)
        run.Tick({});
    std::vector<TurnedUp> turns = TurnsOntoWallsAndCeiling();
    turns.push_back({ "back onto the floor", Quatf::Identity() });
    for (const TurnedUp& turn : turns)
    {
        SCOPED_TRACE(turn.Name);
        run.Stand(turn.Rotation);
        for (int tick = 0; tick < 120; ++tick)
            run.Tick({});
        const Vec3d up = GravityOf(run.Entities, run.Character).Up;
        EXPECT_EQ(run.Support(), SupportKind::Stable);
        EXPECT_NEAR(run.Position().Dot(up), -kReach + kHalfHeight, 0.03f);
        const Vec3d stood = run.Position();
        for (int tick = 0; tick < 60; ++tick)
            run.Tick({});
        EXPECT_LT((run.Position() - stood).Magnitude(), 0.001f);
    }
}

// Turned about up it falls, jumps and stands as the World has it, and goes where the turn takes its wish.
TEST(GravityFrameCharacter, AFrameThatKeepsWorldUpFallsToTheBitAsWithoutOneAndTurnsOnlyTheWish)
{
    const auto runWith = [](const std::function<void(CharacterRun&)>& stand) {
        CharacterRun run(kFloor, Quatf::Identity(), Vec3d(3.3f, 0.7f, -5.1f), kDropped);
        stand(run);
        std::vector<Moment> moments;
        for (int tick = 0; tick < kEnd; ++tick)
        {
            run.Tick(ScriptAt(tick));
            moments.push_back({ run.Position(), run.Velocity(), run.Support() });
        }
        return moments;
    };
    const std::vector<Moment> without =
        runWith([](CharacterRun& run) { run.Entities.RemoveComponent<GravityFrame>(run.Character); });
    for (const float yaw : { 0.0f, 37.0f, 90.0f, 180.0f })
    {
        const std::vector<Moment> with = runWith([&](CharacterRun& run) {
            run.Stand(Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(yaw)));
        });
        const std::size_t sameToTheBit = yaw == 0.0f ? with.size() : static_cast<std::size_t>(kWalksFrom);
        const Quatf turn = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(yaw));
        const Vec3d start = without.front().Position;
        for (std::size_t tick = 0; tick < with.size(); ++tick)
        {
            SCOPED_TRACE(::testing::Message() << "turned by " << yaw << ", tick " << tick);
            if (tick < sameToTheBit)
            {
                ASSERT_EQ(with[tick].Position, without[tick].Position);
                ASSERT_EQ(with[tick].Velocity, without[tick].Velocity);
            }
            ASSERT_LT((with[tick].Position - start - turn.RotateVector(without[tick].Position - start)).Magnitude(), kSameRun);
            ASSERT_EQ(with[tick].Support, without[tick].Support);
        }
    }
}

TEST(GravityFrameCharacter, UnderALowCeilingOfItsOwnItStaysCrouchedUntilItIsOut)
{
    std::vector<Slab> tunnel = kFloor;
    tunnel.push_back({ Vec3d(3.5f, 1.4f + 0.25f, 0.0f), Vec3d(1.5f, 0.25f, 5.0f) }); // a slab 1.4 m up from x = 2 to 5
    struct Crouched
    {
        std::vector<float> Heights;
        Vec3d End;
    };
    const auto through = [&](const Quatf& turn) {
        CharacterRun run(tunnel, turn, Vec3d::Zero(), Vec3d(0.0f, kHalfHeight + 0.05f, 0.0f));
        run.Entities.AddComponent<CharacterCrouch>(run.Character, CharacterCrouch{});
        run.Stand(turn);
        Crouched seen;
        for (int tick = 0; tick < 330; ++tick)
        {
            // It lets go of crouching halfway under.
            run.Tick({ .WishDir = Vec3d(tick >= 30 && tick < 280 ? 0.4f : 0.0f, 0.0f, 0.0f),
                       .Crouch = tick >= 10 && run.LocalPosition().X < 3.0f });
            seen.Heights.push_back(run.Height());
            const Vec3d at = run.LocalPosition();
            EXPECT_TRUE(at.X < 1.8f || at.X > 5.1f || run.Height() < 1.4f) << "it stood up into the ceiling at " << at.X;
        }
        seen.End = run.LocalPosition();
        return seen;
    };
    const Crouched upright = through(Quatf::Identity());
    ASSERT_FLOAT_EQ(*std::ranges::min_element(upright.Heights), 1.2f);
    ASSERT_FLOAT_EQ(upright.Heights.back(), 1.8f) << "out, it stands";
    ASSERT_GT(upright.End.X, 5.4f);
    for (const TurnedUp& turn : FramesOntoAnything())
    {
        const Crouched turned = through(turn.Rotation);
        EXPECT_EQ(turned.Heights, upright.Heights) << turn.Name;
        EXPECT_LE((turned.End - upright.End).Magnitude(), 0.0005f) << turn.Name;
    }
}

namespace
{
// Turns its character onto the wall in the middle of a tick: the step function sees only a const World.
World* gTurningWorld = nullptr;
int gStepsTaken = 0;
std::vector<LocomotionStepInput> gSteps;

LocomotionOutput TurnAtTheSecondStep(const World&, EntityId entity, const LocomotionStepInput& input)
{
    gSteps.push_back(input);
    if (++gStepsTaken == 2)
        (void)SetGravityFrame(*gTurningWorld, entity, Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, -90.0f)), { "test" });
    return LocomotionOutput{ .Velocity = input.Motion.Velocity + input.Fall.Acceleration() * input.DeltaSeconds,
                             .UpAxis = input.Fall.Up };
}
}

TEST(GravityFrameCharacter, AFrameChangedBetweenTwoStepsOfATickIsTheNextStepsAlready)
{
    for (const bool withMover : { false, true })
    {
        SCOPED_TRACE(withMover ? "through its mover" : "with no physics");
        CharacterRun run({}, Quatf::Identity(), Vec3d::Zero(), Vec3d::Zero());
        run.Tick({}); // binds the mover
        run.Entities.TryGet<CharacterMovement>(run.Character)->Mode =
            run.Entities.GetResource<LocomotionModeRegistry>().Register("movement.mode.turning", &TurnAtTheSecondStep);
        run.Entities.TryGet<KinematicState>(run.Character)->Velocity = Vec3d::Zero();
        gTurningWorld = &run.Entities;
        gStepsTaken = 0;
        gSteps.clear();
        StepScaledCharacterTick(run.Entities, withMover ? &run.Movers() : nullptr, run.Character, {}, 1, 1.0f / 60.0f,
                                4 * kActorTimeOne);
        ASSERT_EQ(gSteps.size(), 4u);
        EXPECT_EQ(gSteps[1].Fall.Up, Vec3d::Up());
        EXPECT_EQ(gSteps[2].Fall.Up, Vec3d(1.0f, 0.0f, 0.0f)) << "the step after the turn falls the new way";
        EXPECT_EQ(gSteps[3].Fall.Up, Vec3d(1.0f, 0.0f, 0.0f));
        const Vec3d velocity = run.Velocity();
        EXPECT_NEAR(velocity.X, velocity.Y, 1.0e-5f) << "two steps' fall each way";
        EXPECT_LT(velocity.X, 0.0f);
        if (withMover)
        {
            EXPECT_LT((run.CapsuleUp() - Vec3d(1.0f, 0.0f, 0.0f)).Magnitude(), 1.0e-5f) << "its capsule stands the new way";
        }
    }
}

namespace
{
// Falls, and says nothing of which way it stands.
LocomotionOutput FallSayingNoUp(const World&, EntityId, const LocomotionStepInput& input)
{
    return LocomotionOutput{ .Velocity = input.Motion.Velocity + input.Fall.Acceleration() * input.DeltaSeconds };
}

LocomotionOutput FallWithALongUp(const World& world, EntityId entity, const LocomotionStepInput& input)
{
    LocomotionOutput output = FallSayingNoUp(world, entity, input);
    output.UpAxis = input.Fall.Up * 40.0f;
    return output;
}
}

TEST(GravityFrameCharacter, AModeThatSaysNoUpOrOneOfAnyLengthStandsItsCharacterAlongItsOwn)
{
    for (const LocomotionStepFn step : { &FallSayingNoUp, &FallWithALongUp })
        for (const TurnedUp& turn : FramesOntoAnything())
        {
            SCOPED_TRACE(turn.Name);
            const auto start = [&](CharacterRun& run) {
                run.Entities.TryGet<CharacterMovement>(run.Character)->Mode =
                    run.Entities.GetResource<LocomotionModeRegistry>().Register("movement.mode.falling", step);
                run.Stand(turn.Rotation);
                run.Tick({});
            };
            CharacterRun live(kFloor, turn.Rotation, Vec3d::Zero(), kDropped);
            CharacterRun replayed(kFloor, turn.Rotation, Vec3d::Zero(), kDropped);
            start(live);
            start(replayed);
            for (int tick = 0; tick < 90; ++tick)
            {
                live.Tick({});
                StepCharacterTick(replayed.Entities, &replayed.Movers(), replayed.Character, {}, 1, 1.0f / 60.0f);
                ASSERT_EQ(live.Position(), replayed.Position()) << "tick " << tick;
            }
            EXPECT_EQ(live.Support(), SupportKind::Stable);
            EXPECT_NEAR(live.LocalPosition().Y, kHalfHeight, 0.03f);
            EXPECT_LT((live.CapsuleUp() - UpOf(GravityFrame{ turn.Rotation })).Magnitude(), 1.0e-5f);
        }
}

TEST(GravityFrameCharacter, AnUpAModeAnswersIsMadeUnitOrTheCharactersOwn)
{
    constexpr float inf = std::numeric_limits<float>::infinity();
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    const Vec3d own(1.0f, 0.0f, 0.0f);
    for (const Vec3d& none : { Vec3d::Zero(), Vec3d(0.0f, nan, 0.0f), Vec3d(inf, 0.0f, 0.0f) })
        EXPECT_EQ(UnitUpOr(none, own), own) << none;
    for (const float length : { 1.0e-30f, 0.5f, 3.0f, 1.0e30f })
        EXPECT_LT((UnitUpOr(Vec3d(0.0f, 0.6f, 0.8f) * length, own) - Vec3d(0.0f, 0.6f, 0.8f)).Magnitude(), 1.0e-6f)
            << length;
    for (const TurnedUp& turn : FramesOntoAnything())
    {
        const Vec3d up = UpOf(GravityFrame{ turn.Rotation });
        EXPECT_EQ(UnitUpOr(up, own), up) << "a unit up is kept bit for bit, " << turn.Name;
    }
}

// Held from outside a step, before any mode has answered for the character.
TEST(GravityFrameCharacter, ACharacterNoModeHasMovedIsHeldAndDrivenAlongItsOwnUp)
{
    CharacterRun run({}, Quatf::Identity(), Vec3d::Zero(), Vec3d::Zero());
    run.Stand(TurnedByDegrees(0.0f, 0.0f, -90.0f));
    run.Entities.TryGet<CharacterMovement>(run.Character)->Mode = LocomotionModeId{};
    ASSERT_EQ(run.Read<LocomotionOutput>().UpAxis, Vec3d::Zero());
    MotionBursts& bursts = *run.Entities.TryGet<MotionBursts>(run.Character);
    bursts.Slots[0] = MotionBurst{ .Owner = LeaseOwner{ .Entity = run.Character }, .Velocity = Vec3d(3.0f, 0.0f, 2.0f), .Rises = true };
    HeldMotionSystem held;
    held.Step(run.Entities, 1.0f / 60.0f);
    EXPECT_FLOAT_EQ(run.Read<MotionAxisOverride>().UpVelocity, 3.0f);
    EXPECT_LT((run.Read<MotionAxisOverride>().PlanarVelocity - Vec3d(0.0f, 0.0f, 2.0f)).Magnitude(), 1.0e-6f);

    const World& reader = run.Entities;
    ASSERT_EQ(reader.TryGet<MotionRequest>(run.Character)->UpAxis, Vec3d::Zero());
    StoragePartitionSet partitions;
    partitions.Add(reader.GetEntityPartition(run.Character));
    run.Movers().Reconcile(run.Entities, partitions);
    run.Movers().Drive(run.Entities, partitions, 1.0f / 60.0f);
    EXPECT_LT((run.CapsuleUp() - Vec3d(1.0f, 0.0f, 0.0f)).Magnitude(), 1.0e-5f);
}

TEST(GravityFrameCharacter, AFrameThatIsNotUnitLengthTurnsAsItsUnitDoes)
{
    const TurnedUp turn = Stored(TurnsOntoAnything().back());
    const auto walk = [&](float length) {
        CharacterRun run(kFloor, turn.Rotation, Vec3d::Zero(), kDropped);
        run.Entities.TryGet<GravityFrame>(run.Character)->Rotation = turn.Rotation * length;
        std::vector<Moment> moments;
        for (int tick = 0; tick < kJumpsAt; ++tick)
        {
            run.Tick(ScriptAt(tick));
            moments.push_back({ run.LocalPosition(), run.LocalVelocity(), run.Support() });
        }
        return moments;
    };
    const MovementIntent wish{ .WishDir = Vec3d(0.6f, 0.0f, -0.8f) };
    const Vec3d expected = turn.Rotation.RotateVector(wish.WishDir);
    const std::vector<Moment> unit = walk(1.0f);
    ASSERT_GT(unit.back().Position.X, 2.0f);
    for (const float length : { 1.0e-20f, 0.3f, 7.0f, 1.0e25f })
    {
        SCOPED_TRACE(length);
        const GravityFrame sent{ turn.Rotation * length };
        EXPECT_NEAR(UnitRotationOf(sent).Length(), 1.0f, 1.0e-5f);
        EXPECT_LT((IntentInWorld(wish, sent).WishDir - expected).Magnitude(), 1.0e-5f);
        const Apart apart = Between(walk(length), unit);
        EXPECT_LE(apart.Metres, kSameRun);
        EXPECT_EQ(apart.SupportedOtherwise, 0);
    }
    EXPECT_EQ(UnitRotationOf(GravityFrame{ Quatf(0.0f, 0.0f, 0.0f, 0.0f) }), Quatf::Identity());
    EXPECT_EQ(UnitRotationOf(GravityFrame{ turn.Rotation }), turn.Rotation)
        << "a frame as it is stored is given back bit for bit";
}
