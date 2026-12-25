// Carrying a body through a world link (docs/gameplay/carrying.md, "Through a link").

#include "CarryScene.h"
#include "LinkedScene.h"

#include <math/geometry/3d/ApertureFrame.h>
#include <movement/components/LinkCrossing.h>
#include <physics/LinkPath.h>
#include <world/relocation/Relocation.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

namespace
{
using namespace LinkCrossingTest;

constexpr float kHalfOpening = 1.5f;
constexpr Vec3d kEntry(0.0f, kHalfOpening, -6.0f);
constexpr Vec3d kExit(100.0f, kHalfOpening, 0.0f);
constexpr Vec3d kWindowExit(200.0f, kHalfOpening, 0.0f);
// The heaviest body the carry tests take up.
constexpr float kMass = 100.0f;
constexpr float kHalf = 0.35f;
constexpr float kWalk = 1.5f;
// Metres a second the body may go at while its carrier walks: its walk, and what a swing adds.
constexpr float kMostSpeed = kWalk + 1.0f;
constexpr float kWallBeyond = 1.0f;
constexpr int kDelayTicks = static_cast<int>(BodyCarrySystem::BreakDelay / CarryScene::kDt);

float FlatDistance(const Vec3d& a, const Vec3d& b)
{
    return Vec3d(a.X - b.X, 0.0f, a.Z - b.Z).Magnitude();
}

struct DoorwayOptions
{
    Vec3d Exit = kExit;
    std::uint32_t Directions = DockDirectionBoth;
    bool WallBeyondExit = false;
};

// A doorway ahead of the carrier that leads out of a wall far off, turned `degrees` about up from it.
struct CarryThroughLink : LinkedScene<CarryScene>
{
    explicit CarryThroughLink(float degrees, const DoorwayOptions& options = {})
        : ExitFacing(Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(degrees)))
    {
        const Quatf entryFacing = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f));
        (void)Doorway(kDoor, { kRoom, kRoomAperture, kEntry, entryFacing },
                      { kHall, kHallAperture, options.Exit, ExitFacing }, kHalfOpening, options.Directions);
        FloorAt(options.Exit);
        if (options.WallBeyondExit)
        {
            const Vec3d outward = ExitFacing.RotateVector(Vec3d::Forward());
            (void)Solid(At(options.Exit + outward * (kWallBeyond + 0.05f), ExitFacing), Vec3d(8.0f, 8.0f, 0.05f),
                        std::nullopt);
        }
        Step.GetCharacterMovers().RecordSweeps(true);
    }

    void FloorAt(const Vec3d& place)
    {
        (void)Solid(At(Vec3d(place.X, -0.5f, place.Z)), Vec3d(20.0f, 0.5f, 20.0f), std::nullopt);
    }

    // A second doorway, `ahead` metres in front of the first one's exit and facing it, that leads further off.
    void WindowBeyondTheExit(float ahead)
    {
        const Vec3d at = kExit + ExitFacing.RotateVector(Vec3d::Forward()) * ahead;
        const Quatf facing = ExitFacing * Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f));
        (void)Doorway(kWindow, { kAlcove, kAlcoveAperture, at, facing }, { kAnnex, kAnnexAperture, kWindowExit, {} },
                      kHalfOpening);
        FloorAt(kWindowExit);
    }

    EntityId Walker(const Vec3d& feet, float yaw)
    {
        const EntityId character = Character(feet);
        Entities().AddComponent<LinkCrossing>(character, LinkCrossing{});
        Look(character, yaw);
        return character;
    }

    // The body as a level places it, the near side's `place` seen through the doorway when `past` it.
    EntityId Crate(const Vec3d& place, bool past)
    {
        const Transform3f pose = past ? Door().AToB * At(place) : At(place);
        const StoragePartitionId zone = Runtime.FindZone(past ? kHall : kRoom)->Partition;
        const EntityId body = Solid(pose, Vec3d(kHalf, kHalf, kHalf), BodyMotion::Dynamic, zone);
        Entities().TryGet<RigidBody>(body)->Mass = kMass;
        return body;
    }

    // The carrier `ahead` metres in front of the doorway, looking at it, with a crate it has taken up and holds.
    void Holding(float ahead, bool past, float distance = 1.0f)
    {
        Carrier = Walker(Vec3d(0.0f, 0.0f, kEntry.Z + ahead), 0.0f);
        Body = Crate(Vec3d(0.0f, kHalf + 0.01f, kEntry.Z + ahead - 1.0f - distance), past);
        Tick(2);
        ASSERT_TRUE(Verbs.Take(Carrier, Body, distance).Answer().Accepted());
        Tick(120);
        ASSERT_TRUE(IsHeld(Carrier));
    }

    Vec3d Middle(EntityId body) { return PoseOf(body).Position; }
    float Speed(EntityId body) { return Simulation().GetLinearVelocity(BodyOf(body)).Magnitude(); }
    // How far the body is from where it is held, for a carrier in front of the doorway and a body past it.
    float OffThroughDoor()
    {
        return (Middle(Body) - Door().AToB.TransformPoint(HeldAt(Carrier, Body))).Magnitude();
    }
    void ExpectTurned(const Quatf& rotation, const char* why)
    {
        EXPECT_NEAR(std::abs(PoseOf(Body).Rotation.Dot(rotation)), 1.0f, 1e-3f) << why;
    }
    // Where `before` is now, the straight way or through the doorway either way.
    Vec3d Followed(const Vec3d& before, const Vec3d& now)
    {
        const Vec3d ways[] = { before, Door().AToB.TransformPoint(before), Door().BToA.TransformPoint(before) };
        return *std::ranges::min_element(ways, {}, [&](const Vec3d& way) { return (way - now).Magnitude(); });
    }

    // Ticks while the body is held, checking that it neither jumps nor is kicked across a crossing.
    void TickSmoothly(int ticks)
    {
        for (int tick = 0; tick < ticks && !::testing::Test::HasFailure(); ++tick)
        {
            const Vec3d before = Middle(Body);
            const std::uint32_t walked = Relocated(Carrier);
            Tick();
            ASSERT_TRUE(IsHeld(Carrier)) << tick;
            ASSERT_LT(Speed(Body), kMostSpeed) << tick;
            ASSERT_LT((Middle(Body) - Followed(before, Middle(Body))).Magnitude(), kMostSpeed * kDt + 0.005f) << tick;
            // The walk goes on in the space the carrier came out into.
            if (Relocated(Carrier) != walked)
                Walk(Carrier, Door().AToB.Rotation.RotateVector(Walks[Carrier]));
        }
    }

    Quatf ExitFacing;

protected:
    void AfterStep(PhysicsContext& context) override
    {
        Mover.Physics(context);
        Traversal->Physics(context);
        PropagateTransforms(Entities(), context.Partitions, TransformPropagationDomain::Simulation);
        FixedLogicContext logic{ .Config = context.Config, .Runtime = context.Runtime, .Time = context.Time,
                                 .Entities = context.Entities, .Partitions = context.Partitions };
        Traversal->FixedLogic(logic);
    }
};

// A doorway that comes out beside the carrier, so that what it sees through it is nearer the straight way.
struct CarryBesideItsExit : CarryThroughLink
{
    CarryBesideItsExit()
        : CarryThroughLink(90.0f, { .Exit = Vec3d(2.5f, kHalfOpening, -4.2f) })
    {
        Carrier = Walker(Vec3d(0.0f, 0.0f, kEntry.Z + 0.8f), 0.0f);
        Body = Crate(Vec3d(0.0f, kHalf + 0.01f, kEntry.Z - 1.2f), true);
        Look(Carrier, 0.0f, -0.45f);
        Tick(2);
    }

    void TakeWhatIsSeen()
    {
        const float straight = (Middle(Body) - AimOf(Reader(), Carrier).Origin).Magnitude();
        ASSERT_LT(straight, 2.1f) << "nearer than the doorway makes it";
        ASSERT_TRUE(Verbs.Take(Carrier, Body, 2.2f).Answer().Accepted());
        Tick(120);
        ASSERT_TRUE(IsHeld(Carrier));
    }
};

class CarryThroughLinkTurned : public testing::TestWithParam<float>
{
};

std::string TurnName(const testing::TestParamInfo<float>& turn)
{
    return "Turned" + std::to_string(static_cast<int>(turn.param));
}
} // namespace

TEST_P(CarryThroughLinkTurned, TheDoorwayTurnsTheWayThroughAsSaid)
{
    CarryThroughLink scene(GetParam());
    EXPECT_NEAR(std::abs(scene.Door().AToB.Rotation.Dot(Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(GetParam())))),
                1.0f, 1e-4f);
}

TEST_P(CarryThroughLinkTurned, WhatIsTakenThroughItIsHeldPastItAndPutDownThere)
{
    CarryThroughLink scene(GetParam());
    scene.Holding(0.8f, true);
    EXPECT_EQ(scene.Relocated(scene.Body), 0u) << "it never went through";
    EXPECT_LT(scene.OffThroughDoor(), 0.05f);
    EXPECT_GT(ApertureSignedDistance(scene.Door().FrameB, scene.Middle(scene.Body)), kHalf) << "wholly past it";
    scene.ExpectTurned(scene.Door().AToB.Rotation, "as it was when it was taken");
    const Vec3d heldAt = scene.Middle(scene.Body);
    ASSERT_TRUE(scene.Drop(scene.Carrier).Accepted());
    scene.Tick(90);
    EXPECT_NEAR(scene.Middle(scene.Body).Y, kHalf, 0.03f) << "on the floor";
    EXPECT_LT(FlatDistance(scene.Middle(scene.Body), heldAt), 0.3f) << "where it was let go, past the doorway";
}

TEST_P(CarryThroughLinkTurned, HowFarItIsHeldIsMeasuredThroughTheDoorway)
{
    CarryThroughLink scene(GetParam());
    scene.Holding(0.8f, true);
    ASSERT_GT((scene.Middle(scene.Body) - scene.Feet(scene.Carrier)).Magnitude(), 50.0f);
    scene.Tick(3 * kDelayTicks);
    EXPECT_TRUE(scene.IsHeld(scene.Carrier));
    EXPECT_LT(scene.OffThroughDoor(), 0.05f);
}

TEST_P(CarryThroughLinkTurned, WhatOneWalksThroughWithGoesFirstAndIsKept)
{
    CarryThroughLink scene(GetParam());
    scene.Holding(2.5f, false);
    scene.Walk(scene.Carrier, Vec3d(0.0f, 0.0f, -kWalk));
    for (int tick = 0; tick < 400 && scene.Relocated(scene.Carrier) == 0; ++tick)
    {
        scene.TickSmoothly(1);
        ASSERT_FALSE(scene.Relocated(scene.Body) == 0 && scene.Relocated(scene.Carrier) == 1) << "the body went first";
    }
    ASSERT_EQ(scene.Relocated(scene.Body), 1u);
    ASSERT_EQ(scene.Relocated(scene.Carrier), 1u);
    scene.TickSmoothly(60);
    scene.Walk(scene.Carrier, Vec3d::Zero());
    scene.TickSmoothly(60);
    EXPECT_LT((scene.Middle(scene.Body) - scene.HeldAt(scene.Carrier, scene.Body)).Magnitude(), 0.05f)
        << "held the straight way again";
    scene.ExpectTurned(scene.Door().AToB.Rotation, "turned as the doorway turned its carrier");
    EXPECT_GT((scene.Middle(scene.Body) - kEntry).Magnitude(), 50.0f) << "both on the far side";
}

TEST_P(CarryThroughLinkTurned, OneWhoBacksThroughFirstKeepsWhatFollows)
{
    CarryThroughLink scene(GetParam());
    scene.Carrier = scene.Walker(Vec3d(0.0f, 0.0f, kEntry.Z + 1.2f), std::numbers::pi_v<float>);
    scene.Body = scene.Crate(Vec3d(0.0f, kHalf + 0.01f, kEntry.Z + 2.8f), false);
    scene.Tick(2);
    ASSERT_TRUE(scene.Take(scene.Carrier, scene.Body).Accepted());
    scene.Tick(120);
    scene.Walk(scene.Carrier, Vec3d(0.0f, 0.0f, -kWalk));
    for (int tick = 0; tick < 400 && scene.Relocated(scene.Body) == 0; ++tick)
    {
        scene.TickSmoothly(1);
        ASSERT_FALSE(scene.Relocated(scene.Body) == 1 && scene.Relocated(scene.Carrier) == 0)
            << "the carrier went first";
    }
    ASSERT_EQ(scene.Relocated(scene.Body), 1u);
    ASSERT_EQ(scene.Relocated(scene.Carrier), 1u);
    scene.Walk(scene.Carrier, Vec3d::Zero());
    scene.TickSmoothly(60);
    EXPECT_LT((scene.Middle(scene.Body) - scene.HeldAt(scene.Carrier, scene.Body)).Magnitude(), 0.05f);
}

TEST_P(CarryThroughLinkTurned, AWallBeyondTheExitStopsItAndItComesBack)
{
    CarryThroughLink scene(GetParam(), { .WallBeyondExit = true });
    scene.Holding(2.5f, false);
    scene.Walk(scene.Carrier, Vec3d(0.0f, 0.0f, -kWalk));
    for (int tick = 0; tick < 400 && scene.Feet(scene.Carrier).Z > kEntry.Z + 0.6f; ++tick)
        scene.TickSmoothly(1);
    scene.Walk(scene.Carrier, Vec3d::Zero());
    scene.TickSmoothly(60);
    ASSERT_EQ(scene.Relocated(scene.Body), 1u);
    ASSERT_EQ(scene.Relocated(scene.Carrier), 0u);
    const Vec3d past = scene.ExitFacing.RotateVector(Vec3d::Forward());
    EXPECT_LT((scene.Middle(scene.Body) - kExit).Dot(past), kWallBeyond - kHalf + 0.02f) << "in front of the wall";
    EXPECT_GT(ApertureSignedDistance(scene.Door().FrameB, scene.Middle(scene.Body)), 0.0f);

    scene.Walk(scene.Carrier, Vec3d(0.0f, 0.0f, kWalk));
    scene.TickSmoothly(90);
    scene.Walk(scene.Carrier, Vec3d::Zero());
    scene.TickSmoothly(60);
    EXPECT_EQ(scene.Relocated(scene.Body), 2u) << "back through";
    EXPECT_LT((scene.Middle(scene.Body) - scene.HeldAt(scene.Carrier, scene.Body)).Magnitude(), 0.05f);
}

TEST_P(CarryThroughLinkTurned, TurningSoTheLineMissesTheOpeningLetsGoAfterTheDelay)
{
    CarryThroughLink scene(GetParam());
    scene.Carrier = scene.Walker(Vec3d(1.0f, 0.0f, kEntry.Z + 0.8f), 0.0f);
    scene.Body = scene.Crate(Vec3d(1.0f, kHalf + 0.01f, kEntry.Z - 0.6f), true);
    scene.Tick(2);
    ASSERT_TRUE(scene.Verbs.Take(scene.Carrier, scene.Body, 2.0f).Answer().Accepted());
    scene.Tick(120);
    ASSERT_TRUE(scene.IsHeld(scene.Carrier));

    const float radius = Vec3d(kHalf, kHalf, kHalf).Magnitude();
    int missed = 0;
    for (int tick = 1; tick <= 240 && scene.IsHeld(scene.Carrier); ++tick)
    {
        scene.Look(scene.Carrier, -1.05f * std::min(1.0f, static_cast<float>(tick) / 90.0f));
        const Vec3d eye = AimOf(scene.Reader(), scene.Carrier).Origin;
        const Vec3d seen = scene.Door().BToA.TransformPoint(scene.Middle(scene.Body));
        missed += CrossApertureFromFront(scene.Door().FrameA, eye, seen, radius) ? 0 : 1;
        scene.Tick();
    }
    EXPECT_TRUE(scene.IsOver(scene.Carrier));
    EXPECT_NEAR(missed, kDelayTicks, 3);
    const Vec3d across = scene.ExitFacing.RotateVector(Vec3d::Right());
    const float aside = std::abs((scene.Middle(scene.Body) - kExit).Dot(across));
    scene.Tick(60);
    EXPECT_LT(std::abs((scene.Middle(scene.Body) - kExit).Dot(across)), aside + 0.3f) << "not dragged on";
}

TEST_P(CarryThroughLinkTurned, ASecondLinkInTheWayPartsThemAndLeavesItThere)
{
    CarryThroughLink scene(GetParam());
    scene.WindowBeyondTheExit(1.2f);
    scene.Carrier = scene.Walker(Vec3d(0.0f, 0.0f, kEntry.Z + 0.8f), 0.0f);
    scene.Body = scene.Crate(Vec3d(0.0f, kHalf + 0.01f, kEntry.Z - 0.6f), true);
    scene.Tick(2);
    ASSERT_TRUE(scene.Verbs.Take(scene.Carrier, scene.Body, 2.0f).Answer().Accepted());
    float wentAt = 0.0f;
    for (int tick = 0; tick < 240 && scene.Relocated(scene.Body) == 0; ++tick)
    {
        wentAt = scene.Speed(scene.Body);
        scene.Tick();
    }
    ASSERT_EQ(scene.Relocated(scene.Body), 1u) << "through the second link";
    const Vec3d out = scene.Middle(scene.Body);
    const float going = scene.Speed(scene.Body);
    EXPECT_NEAR(going, wentAt, 0.5f) << "not kicked by the crossing";
    EXPECT_LT((out - kWindowExit).Magnitude(), 3.0f);
    scene.Tick(2);
    EXPECT_TRUE(scene.IsOver(scene.Carrier));
    // Let go as it went: on only as far as it was already going, and not taken back.
    EXPECT_EQ(scene.Relocated(scene.Body), 1u);
    EXPECT_LT((scene.Middle(scene.Body) - out).Magnitude(), going * 2.0f * kDt + 0.02f);
}

TEST_P(CarryThroughLinkTurned, WhatIsPastTheWallBesideTheDoorwayIsOutOfReach)
{
    CarryThroughLink scene(GetParam());
    const float beside = 2.0f * kHalfOpening;
    const EntityId carrier = scene.Walker(Vec3d(beside, 0.0f, kEntry.Z + 0.8f), 0.0f);
    const EntityId crate = scene.Crate(Vec3d(beside, kHalf + 0.01f, kEntry.Z - 0.6f), true);
    scene.Tick(2);
    EXPECT_TRUE(Refused(scene.Take(carrier, crate), CarryRefusal::OutOfReach));
}

// Its middle is past the doorway, and its carrier looks at the half that is not.
TEST_P(CarryThroughLinkTurned, WhatSticksOutOfTheDoorwayIsTakenUpByThatHalf)
{
    CarryThroughLink scene(GetParam());
    constexpr float kAhead = 1.0f;
    const Vec3d middle(0.0f, kHalf + 0.01f, kEntry.Z - 0.1f);
    scene.Carrier = scene.Walker(Vec3d(0.0f, 0.0f, kEntry.Z + kAhead), 0.0f);
    scene.Body = scene.Crate(middle, true);
    const float eye = CarryScene::kStand + CarryScene::kEye;
    scene.Look(scene.Carrier, 0.0f, std::atan2(middle.Y - eye, kAhead - 0.15f));
    scene.Tick(2);
    ASSERT_EQ(scene.Simulation().LinkImageCount(), 2u) << "of the crate and of the carrier";
    ASSERT_TRUE(scene.Verbs.Take(scene.Carrier, scene.Body, 1.0f).Answer().Accepted());
    scene.Tick(120);
    EXPECT_TRUE(scene.IsHeld(scene.Carrier));
    EXPECT_LT(scene.OffThroughDoor(), 0.05f);
}

TEST_P(CarryThroughLinkTurned, ALinkThatGoesPartsThemAndLeavesItWhereItIs)
{
    CarryThroughLink scene(GetParam());
    scene.Holding(0.8f, true);
    const Vec3d heldAt = scene.Middle(scene.Body);
    scene.CloseTheLink();
    scene.Tick(2);
    EXPECT_TRUE(scene.IsOver(scene.Carrier));
    EXPECT_LT((scene.Middle(scene.Body) - heldAt).Magnitude(), 0.05f);
}

TEST_P(CarryThroughLinkTurned, ATeleportStillPartsThem)
{
    CarryThroughLink scene(GetParam());
    scene.Holding(0.8f, true);
    const Transform3f away(Vec3d(0.0f, 0.0f, 10.0f), Quatf::Identity(), Vec3d::One());
    ASSERT_EQ(RelocateEntity(scene.Entities(), scene.Carrier, RigidRelocation{ .Mapping = away }).Outcome,
              RelocationOutcome::Relocated);
    scene.Tick(2);
    EXPECT_TRUE(scene.IsOver(scene.Carrier));
}

INSTANTIATE_TEST_SUITE_P(EachTurn, CarryThroughLinkTurned, testing::Values(0.0f, 30.0f, 90.0f, 180.0f), TurnName);

TEST(CarryThroughLink, WhatIsSeenThroughADoorwayIsHeldThroughItThoughNearerTheStraightWay)
{
    CarryBesideItsExit scene;
    scene.TakeWhatIsSeen();
    EXPECT_EQ(scene.Relocated(scene.Body), 0u) << "not brought round to the near side";
    const Vec3d held = scene.Door().AToB.TransformPoint(scene.HeldAt(scene.Carrier, scene.Body));
    EXPECT_LT((scene.Middle(scene.Body) - held).Magnitude(), 0.05f);
}

TEST(CarryThroughLink, AThrowGoesTheWayItIsHeldByWhereverItsCarrierHasTurned)
{
    CarryBesideItsExit scene;
    scene.TakeWhatIsSeen();
    constexpr float kThrow = 3.0f;
    scene.Look(scene.Carrier, std::numbers::pi_v<float>);
    const PhysicsBodyId body = scene.BodyOf(scene.Body);
    const Vec3d before = scene.Simulation().GetLinearVelocity(body);
    ASSERT_TRUE(scene.Drop(scene.Carrier, kThrow).Accepted());
    const Vec3d thrown = scene.Simulation().GetLinearVelocity(body) - before;
    const Vec3d aimed = scene.Door().AToB.Rotation.RotateVector(AimOf(scene.Reader(), scene.Carrier).Direction);
    EXPECT_LT((thrown - aimed * kThrow).Magnitude(), 1e-3f);
}

TEST(CarryThroughLink, WhatIsPastAnEndThatLetsNobodyInIsOutOfReach)
{
    CarryThroughLink scene(0.0f, { .Directions = DockDirectionBToA });
    const EntityId carrier = scene.Walker(Vec3d(0.0f, 0.0f, kEntry.Z + 0.8f), 0.0f);
    const EntityId crate = scene.Crate(Vec3d(0.0f, kHalf + 0.01f, kEntry.Z - 0.6f), true);
    scene.Look(carrier, 0.0f, -0.73f); // at the crate
    scene.Tick(2);
    EXPECT_TRUE(Refused(scene.Take(carrier, crate), CarryRefusal::OutOfReach));
}

// A step from walking in, their eye is through the doorway and the rest of them is not.
TEST(CarryThroughLink, WithTheirEyePastTheDoorwayTheyTakeUpWhatIsThereAndKeepIt)
{
    CarryThroughLink scene(90.0f);
    constexpr float kMiddleToTheDoorway = 0.35f;
    constexpr float kEyePastTheDoorway = 0.25f;
    constexpr float kDownAtTheCrate = -0.4f;
    scene.Carrier = scene.Walker(Vec3d(0.0f, 0.0f, kEntry.Z + kMiddleToTheDoorway), 0.0f);
    scene.Entities().TryGet<AimOrigin>(scene.Carrier)->Offset =
        Vec3d::Up() * CarryScene::kEye + Vec3d::Forward() * (kMiddleToTheDoorway + kEyePastTheDoorway);
    scene.Body = scene.Crate(Vec3d(0.0f, kHalf + 0.01f, kEntry.Z - 1.8f), true);
    scene.Look(scene.Carrier, 0.0f, kDownAtTheCrate);
    scene.Tick(2);
    ASSERT_TRUE(scene.Verbs.Take(scene.Carrier, scene.Body).Answer().Accepted());
    scene.Tick(4 * kDelayTicks);
    EXPECT_TRUE(scene.IsHeld(scene.Carrier)) << "it is not let go for a line that misses the opening";
    EXPECT_EQ(scene.Relocated(scene.Carrier), 0u) << "they have not gone in";
}

TEST(CarryThroughLink, AnEyeMeetsABodyByTheOpeningItIsPastAndByNoOther)
{
    constexpr float kBodyRadius = 0.2f;
    const LocalCollisionKey held{ kDoor, DockSide::A };
    const ApertureFrame opening = MakeApertureFrame(Transform3f::Identity(), Vec2d(1.0f, 1.0f));
    const Vec3d inFront = opening.Normal * 0.5f;
    const Vec3d behind = opening.Normal * -0.5f;
    const Vec3d body = opening.Normal * -1.5f;
    const Vec3d roundTheEdge = body + opening.Right * 9.0f;
    LinkPath none;
    LinkPath pastIt;
    ASSERT_TRUE(pastIt.Append(held));
    LinkPath pastAnother;
    ASSERT_TRUE(pastAnother.Append(LocalCollisionKey{ kWindow, DockSide::A }));

    EXPECT_TRUE(EyeMeetsBodyBy(held, opening, inFront, none, body, kBodyRadius));
    EXPECT_FALSE(EyeMeetsBodyBy(held, opening, inFront, none, roundTheEdge, kBodyRadius));
    EXPECT_TRUE(EyeMeetsBodyBy(held, opening, behind, pastIt, body, kBodyRadius));
    EXPECT_FALSE(EyeMeetsBodyBy(held, opening, inFront, pastAnother, body, kBodyRadius))
        << "the eye is in a third zone";
}
