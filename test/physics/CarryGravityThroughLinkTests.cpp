// Carrying through links that take gravity along and links that leave it (docs/gameplay/carrying.md, "Whose gravity").

#include "../support/AngleBetween.h"
#include "LinkedCarryScene.h"

#include <math/geometry/3d/ApertureFrame.h>
#include <world/relocation/Relocation.h>
#include <zone/CrossingAdmission.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace
{
using namespace LinkCrossingTest;

constexpr float kHalfOpening = 1.5f;
constexpr float kDoorAhead = 6.0f;
constexpr float kHalf = 0.25f;
constexpr float kMass = 20.0f;
constexpr float kWalk = 1.5f;
const Vec3d kNear(0.0f, 300.0f, 0.0f);
const Vec3d kFar(3000.0f, 0.0f, 0.0f);

Quatf AboutUp(float degrees) { return Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(degrees)); }

struct WayThrough
{
    std::string Name;
    Quatf Room;     // how the near room is turned, and its carrier's gravity with it
    Quatf LinkTurn; // what the link does to the World
    LinkGravity Gravity = LinkGravity::Preserved;
    bool CarrierHasNoFrame = false;
};

// Who goes through when a carrier walks to the doorway and on, and back out of it again.
struct Approach
{
    std::string Name;
    float Yaw = 0.0f; // of the carrier, which walks straight ahead of the room whatever way it looks
    float Aside = 0.0f;
    bool BodyFirst = false;
    bool CarrierFirst = false;
};

const std::array<Approach, 3> kApproaches{ {
    { "the crate goes first", 0.0f, 0.0f, true, false },
    { "the carrier goes first", std::numbers::pi_v<float>, 0.0f, false, true },
    { "both go in one tick", std::numbers::pi_v<float> / -2.0f, -0.6f, false, false },
} };

// A room with a doorway in the wall ahead, and the floor of the room it leads to. Places are in the near room's axes,
// through the doorway as if nothing were there.
struct GravityDoorway : LinkedCarryScene
{
    explicit GravityDoorway(const WayThrough& way)
        : Room(kNear, CanonicalGravityFrame(way.Room).value(), Vec3d::One())
        , Way(way)
    {
        const Transform3f entry = Room * At(Vec3d(0.0f, kHalfOpening, -kDoorAhead), AboutUp(180.0f));
        const Quatf exitFacing = (way.LinkTurn * Room.Rotation).Normalized();
        (void)Doorway(kDoor, { kRoom, kRoomAperture, entry.Position, entry.Rotation },
                      { kHall, kHallAperture, kFar, exitFacing }, kHalfOpening, DockDirectionBoth, way.Gravity);
        (void)Solid(Room * At(Vec3d(0.0f, -0.5f, 0.0f)), Vec3d(10.0f, 0.5f, 10.0f), std::nullopt);
    }

    void FloorPastTheDoorwayGoesOn()
    {
        (void)Solid(Door().AToB * Room * At(Vec3d(0.0f, -0.5f, -kDoorAhead)), Vec3d(10.0f, 0.5f, 10.0f), std::nullopt);
    }

    void CarrierWithACrate(const Approach& approach)
    {
        StartYaw = approach.Yaw;
        Carrier = CharacterThatCrosses(Room * At(Vec3d(approach.Aside, 0.0f, 2.5f - kDoorAhead)));
        if (Way.CarrierHasNoFrame)
            Entities().RemoveComponent<GravityFrame>(Carrier);
        Look(Carrier, StartYaw);
        const Vec3d ahead = Quatf::FromAxisAngle(Vec3d::Up(), StartYaw).RotateVector(Vec3d::Forward()) * 1.4f;
        Body = Solid(Room * At(Vec3d(approach.Aside, kHalf, 2.5f - kDoorAhead) + ahead), Vec3d(kHalf, kHalf, kHalf),
                     BodyMotion::Dynamic);
        Entities().TryGet<RigidBody>(Body)->Mass = kMass;
        Entities().TryGet<RigidBody>(Body)->Asleep = true;
        Tick(2);
        ASSERT_TRUE(Take(Carrier, Body).Accepted());
        Tick(90);
    }

    bool IsPast(EntityId entity) { return Relocated(entity) % 2 == 1; }
    Transform3f AsIfNothingWereThere(EntityId entity)
    {
        const Transform3f pose = Reader().TryGet<LocalTransform>(entity)->Value;
        return InverseRigidMapping(Room) * (IsPast(entity) ? Door().BToA * pose : pose);
    }
    Vec3d UpBefore() { return Room.Rotation.RotateVector(Vec3d::Up()); }
    Vec3d UpPast()
    {
        return Way.Gravity == LinkGravity::Carried ? Door().AToB.Rotation.RotateVector(UpBefore()) : UpBefore();
    }

    // Along the room, whatever a link has done to the look.
    void WalkAlong(const Vec3d& velocity)
    {
        const float turned = Reader().TryGet<LookOrientation>(Carrier)->Yaw - StartYaw;
        Walk(Carrier, Quatf::FromAxisAngle(Vec3d::Up(), turned).RotateVector(velocity));
    }

    Transform3f Room;
    WayThrough Way;
    float StartYaw = 0.0f;
};

struct Step
{
    bool CarrierIsPast = false;
    bool BodyIsPast = false;
    Transform3f Crate;
};

// In at the doorway, a stop, and back.
std::vector<Step> ThereAndBack(const WayThrough& way, const Approach& approach)
{
    GravityDoorway scene(way);
    scene.FloorPastTheDoorwayGoesOn();
    scene.CarrierWithACrate(approach);
    const GravityFrame carriersAtFirst = GravityFrameOf(scene.Reader(), scene.Carrier);
    std::vector<Step> steps;
    constexpr int kThere = 180;
    constexpr int kStop = 60;
    for (int tick = 0; tick < 2 * (kThere + kStop) && !testing::Test::HasFailure(); ++tick)
    {
        const bool walks = tick % (kThere + kStop) < kThere;
        const float along = tick < kThere + kStop ? -kWalk : kWalk;
        scene.WalkAlong(Vec3d(0.0f, 0.0f, walks ? along : 0.0f));
        scene.Tick();
        EXPECT_TRUE(scene.IsHeld(scene.Carrier)) << tick;
        steps.push_back(
            { scene.IsPast(scene.Carrier), scene.IsPast(scene.Body), scene.AsIfNothingWereThere(scene.Body) });
        const Vec3d up = steps.back().BodyIsPast ? scene.UpPast() : scene.UpBefore();
        EXPECT_LT((UpOf(scene.Reader(), scene.Body) - up).Magnitude(), 1.0e-5f) << tick;
    }
    EXPECT_EQ(scene.Relocated(scene.Carrier), 2u);
    EXPECT_EQ(scene.Relocated(scene.Body), 2u);
    EXPECT_TRUE(SameFrameBytes(GravityFrameOf(scene.Reader(), scene.Carrier), carriersAtFirst));
    EXPECT_TRUE(SameFrameBytes(GravityFrameOf(scene.Reader(), scene.Body), carriersAtFirst));
    return steps;
}

std::vector<WayThrough> LevelWaysThrough()
{
    const Quatf wall = TurnedByDegrees(0.0f, 0.0f, 90.0f);
    const Quatf ceiling = TurnedByDegrees(180.0f, 0.0f, 0.0f);
    const Quatf odd = TurnedByDegrees(37.0f, 71.0f, -112.0f);
    return { { "carried onto no axis at all by one who had no frame", {}, odd, LinkGravity::Carried, true },
             { "carried from the floor onto a wall", {}, wall, LinkGravity::Carried },
             { "carried from a wall onto no axis at all", wall, odd, LinkGravity::Carried },
             { "carried onto the ceiling", {}, ceiling, LinkGravity::Carried },
             { "carried and turned about up", {}, AboutUp(90.0f), LinkGravity::Carried },
             { "preserved along a wall", wall, wall * AboutUp(90.0f) * wall.Conjugate(), LinkGravity::Preserved },
             { "preserved from floor to floor", {}, AboutUp(90.0f), LinkGravity::Preserved } };
}
} // namespace

TEST(CarryGravityThroughLink, ACrateGoesThereAndBackAsThroughAPlainDoorwayWhoeverGoesFirst)
{
    // The far room is three kilometres off, where a float is a quarter of a millimetre.
    constexpr float kSame = 0.01f;
    constexpr float kSameTurn = 0.01f;
    for (const Approach& approach : kApproaches)
    {
        const std::vector<Step> plain = ThereAndBack({ "plain", {}, {} }, approach);
        const auto firstPast = [&](auto isPast) { return std::ranges::find_if(plain, isPast) - plain.begin(); };
        const auto body = firstPast([](const Step& step) { return step.BodyIsPast; });
        const auto carrier = firstPast([](const Step& step) { return step.CarrierIsPast; });
        ASSERT_EQ(body < carrier, approach.BodyFirst) << approach.Name;
        ASSERT_EQ(carrier < body, approach.CarrierFirst) << approach.Name;
        for (const WayThrough& way : LevelWaysThrough())
        {
            SCOPED_TRACE(way.Name + ", " + approach.Name);
            const std::vector<Step> steps = ThereAndBack(way, approach);
            ASSERT_EQ(steps.size(), plain.size());
            for (std::size_t tick = 0; tick < steps.size(); ++tick)
            {
                ASSERT_LT((steps[tick].Crate.Position - plain[tick].Crate.Position).Magnitude(), kSame) << tick;
                ASSERT_LT(AngleBetween(steps[tick].Crate.Rotation, plain[tick].Crate.Rotation), kSameTurn) << tick;
            }
        }
    }
}

// Held with a little less than it weighs, so the pull is at its limit in every tick and the crate sinks as it goes.
TEST(CarryGravityThroughLink, ACrateThatIsJustTooHeavySinksAsItCrossesAsInAPlainDoorway)
{
    constexpr float kTooLittle = 0.97f * kMass * 9.81f;
    const auto sinksAsItCrosses = [=](const WayThrough& way) {
        GravityDoorway scene(way);
        scene.FloorPastTheDoorwayGoesOn();
        scene.CarrierWithACrate(kApproaches[0]);
        scene.Entities().TryGet<BodyCarry>(scene.Carrier)->MaxForce = kTooLittle;
        scene.WalkAlong(Vec3d(0.0f, 0.0f, -kWalk));
        std::vector<Vec3d> places;
        for (int tick = 0; tick < 70; ++tick)
        {
            scene.Tick();
            const PhysicsConstraintId hold = scene.Carry.ConstraintOf(scene.Carrier);
            EXPECT_NEAR(scene.Simulation().GetConstraintTelemetry(hold).Force, kTooLittle, 0.5f) << tick;
            places.push_back(scene.AsIfNothingWereThere(scene.Body).Position);
        }
        EXPECT_TRUE(scene.IsPast(scene.Body));
        return places;
    };
    const std::vector<Vec3d> plain = sinksAsItCrosses({ "plain", {}, {} });
    EXPECT_LT(plain.back().Y, plain.front().Y - 0.1f);
    for (const WayThrough& way : LevelWaysThrough())
    {
        SCOPED_TRACE(way.Name);
        const std::vector<Vec3d> places = sinksAsItCrosses(way);
        for (std::size_t tick = 0; tick < places.size(); ++tick)
            ASSERT_LT((places[tick] - plain[tick]).Magnitude(), 0.01f) << tick;
    }
}

// The pull is at its limit as a crate is taken up, along the axes that the carrier has where the crate is.
TEST(CarryGravityThroughLink, ACrateThatLiesPastTheDoorwayIsTakenUpAsThroughAPlainOne)
{
    const auto takenUp = [](const WayThrough& way) {
        GravityDoorway scene(way);
        scene.FloorPastTheDoorwayGoesOn();
        scene.Carrier = scene.CharacterThatCrosses(scene.Room * scene.At(Vec3d(0.0f, 0.0f, 0.8f - kDoorAhead)));
        const Transform3f lies = scene.Room * scene.At(Vec3d(0.0f, kHalf + 0.01f, -0.8f - kDoorAhead));
        scene.Body = scene.Solid(scene.Door().AToB * lies, Vec3d(kHalf, kHalf, kHalf), BodyMotion::Dynamic,
                                 scene.Runtime.FindZone(kHall)->Partition);
        scene.Entities().TryGet<RigidBody>(scene.Body)->Mass = kMass;
        const GravityFrame carriers = GravityFrameOf(scene.Reader(), scene.Carrier);
        scene.Entities().AddComponent<GravityFrame>(scene.Body, GravityFramePast(scene.Door(), DockSide::A, carriers));
        scene.Tick(2);
        EXPECT_TRUE(scene.Take(scene.Carrier, scene.Body).Accepted());
        std::vector<Vec3d> places;
        for (int tick = 0; tick < 90; ++tick)
        {
            scene.Tick();
            const Vec3d past = scene.Reader().TryGet<LocalTransform>(scene.Body)->Value.Position;
            places.push_back(InverseRigidMapping(scene.Room).TransformPoint(scene.Door().BToA.TransformPoint(past)));
        }
        EXPECT_TRUE(scene.IsHeld(scene.Carrier));
        EXPECT_EQ(scene.Relocated(scene.Body), 0u);
        return places;
    };
    const std::vector<Vec3d> plain = takenUp({ "plain", {}, {} });
    ASSERT_GT(plain.back().Y, 1.0f) << "it was taken up";
    for (const WayThrough& way : LevelWaysThrough())
    {
        SCOPED_TRACE(way.Name);
        const std::vector<Vec3d> places = takenUp(way);
        for (std::size_t tick = 0; tick < places.size(); ++tick)
            ASSERT_LT((places[tick] - plain[tick]).Magnitude(), 0.01f) << tick;
    }
}

namespace
{
// A carrier that walks in at a doorway onto a wall with its crate ahead of it, up to the tick in which it goes through.
struct AboutToGoThrough : GravityDoorway
{
    AboutToGoThrough()
        : GravityDoorway({ "onto a wall", {}, TurnedByDegrees(0.0f, 0.0f, 90.0f), LinkGravity::Carried })
    {
        FloorPastTheDoorwayGoesOn();
        CarrierWithACrate(kApproaches[0]);
        WalkAlong(Vec3d(0.0f, 0.0f, -kWalk));
        for (int tick = 0; tick < 400 && !GoesThroughThisTick(); ++tick)
            Tick();
    }

    // Its middle is less than a tick's walk from the plane.
    bool GoesThroughThisTick()
    {
        const Vec3d middle = Reader().TryGet<LocalTransform>(Carrier)->Value.Position;
        return ApertureSignedDistance(Door().FrameA, middle) < kWalk * kDt;
    }
};
} // namespace

TEST(CarryGravityThroughLink, GravityTurnedFromOutsideInTheTickItGoesThroughFlingsNothing)
{
    enum class Turned
    {
        BeforeTheTick,
        BetweenTheStepAndTheLink,
        AfterTheTick,
    };
    // The crate has a quarter turn to come round, which it does at 7.5. Put straight where it is held it would go at 100.
    constexpr float kFastestSwing = 9.0f;
    for (const Turned when : { Turned::BeforeTheTick, Turned::BetweenTheStepAndTheLink, Turned::AfterTheTick })
    {
        SCOPED_TRACE(static_cast<int>(when));
        AboutToGoThrough scene;
        // What was ahead is underfoot then, and the carrier goes on the way it went.
        const auto turnGravity = [&] {
            const Quatf turn = TurnedByDegrees(90.0f, 0.0f, 0.0f);
            const Quatf before = UnitRotationOf(GravityFrameOf(scene.Reader(), scene.Carrier));
            EXPECT_TRUE(SetGravityAndTurnBody(scene.Entities(), scene.Carrier, before * turn, { "test" }));
            scene.Walk(scene.Carrier, turn.Conjugate().RotateVector(scene.Walks[scene.Carrier]));
        };
        if (when == Turned::BeforeTheTick)
            turnGravity();
        if (when == Turned::BetweenTheStepAndTheLink)
            scene.BeforeCrossings = turnGravity;
        ASSERT_EQ(scene.Relocated(scene.Carrier), 0u);
        for (int tick = 0; tick < 60; ++tick)
        {
            scene.Tick();
            scene.BeforeCrossings = nullptr;
            if (tick == 0)
            {
                ASSERT_EQ(scene.Relocated(scene.Carrier), 1u) << "it goes through in this tick";
                if (when == Turned::AfterTheTick)
                    turnGravity();
                continue;
            }
            ASSERT_TRUE(scene.IsHeld(scene.Carrier)) << tick;
            ASSERT_LT((UpOf(scene.Reader(), scene.Body) - UpOf(scene.Reader(), scene.Carrier)).Magnitude(), 1.0e-5f);
            const Vec3d carriers = scene.Reader().TryGet<KinematicState>(scene.Carrier)->Velocity;
            const Vec3d crates = scene.Simulation().GetLinearVelocity(scene.BodyOf(scene.Body));
            ASSERT_LT((crates - carriers).Magnitude(), kFastestSwing) << tick;
        }
        EXPECT_LT(scene.Off(), 0.05f);
    }
}

TEST(CarryGravityThroughLink, ATeleportInTheTickOfACrossingLetsGo)
{
    for (const bool carrierIsMoved : { true, false })
    {
        SCOPED_TRACE(carrierIsMoved ? "the carrier" : "the crate");
        AboutToGoThrough scene;
        scene.BeforeCrossings = [&] {
            const Transform3f aside(Vec3d(0.0f, 0.0f, 0.05f), Quatf::Identity(), Vec3d::One());
            ASSERT_EQ(RelocateEntity(scene.Entities(), carrierIsMoved ? scene.Carrier : scene.Body,
                                     { .Mapping = aside }).Outcome,
                      RelocationOutcome::Relocated);
        };
        const std::uint32_t before = scene.Relocated(scene.Carrier);
        scene.Tick();
        scene.BeforeCrossings = nullptr;
        ASSERT_EQ(scene.Relocated(scene.Carrier) - before, carrierIsMoved ? 2u : 1u) << "it went through as well";
        scene.Tick();
        EXPECT_TRUE(scene.IsOver(scene.Carrier));
    }
}

// Out of a leaning wall and down onto the floor below it, gravity left as it was: the carrier keeps its up and looks
// where the doorway's rule for an aim says, and the crate is brought round to there.
TEST(CarryGravityThroughLink, ThroughALeaningDoorwayThatLeavesGravityItIsKeptAndNotFlung)
{
    constexpr float kFastestSwing = 14.0f;
    struct Leaning
    {
        float Lean;
        const Approach& Goes;
    };
    for (const auto& [lean, approach] : { Leaning{ 30.0f, kApproaches[0] }, Leaning{ 30.0f, kApproaches[1] },
                                          Leaning{ -45.0f, kApproaches[0] } })
    {
        SCOPED_TRACE(std::to_string(lean) + ", " + approach.Name);
        GravityDoorway scene({ "leaning", {}, TurnedByDegrees(lean, 0.0f, 0.0f) });
        (void)scene.Solid(scene.At(kFar - Vec3d(0.0f, 4.0f, 0.0f)), Vec3d(20.0f, 0.5f, 20.0f), std::nullopt);
        scene.CarrierWithACrate(approach);
        for (int tick = 0; tick < 360; ++tick)
        {
            scene.WalkAlong(Vec3d(0.0f, 0.0f, scene.IsPast(scene.Carrier) ? 0.0f : -kWalk));
            scene.Tick();
            ASSERT_TRUE(scene.IsHeld(scene.Carrier)) << tick;
            ASSERT_EQ(UpOf(scene.Reader(), scene.Body), Vec3d::Up()) << tick;
            const Vec3d carriers = scene.Reader().TryGet<KinematicState>(scene.Carrier)->Velocity;
            const Vec3d crates = scene.Simulation().GetLinearVelocity(scene.BodyOf(scene.Body));
            if (scene.IsPast(scene.Carrier) == scene.IsPast(scene.Body))
            {
                ASSERT_LT((crates - carriers).Magnitude(), kFastestSwing) << tick;
            }
        }
        ASSERT_TRUE(scene.IsPast(scene.Carrier) && scene.IsPast(scene.Body));
        EXPECT_LT(scene.Off(), 0.03f);
    }
}
