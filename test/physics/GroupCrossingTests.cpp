// A group of bodies through a link (docs/zone/links.md, "Bodies").

#include "LimbedBody.h"
#include "LinkedRoomsCrates.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <ranges>
#include <string>
#include <vector>

namespace
{
using namespace LinkCrossingTest;
using far_places::Facings;

const std::array kBeforeAndBehind{ Limb{ .At = Vec3d(0.0f, 0.0f, 0.5f) }, Limb{ .At = Vec3d(0.0f, 0.0f, -0.5f) } };
const std::array kToOneSide{ Limb{ .At = Vec3d(0.6f, 0.0f, 0.0f) } };

struct LimbedCrates : Crates
{
    using Crates::Crates;

    EntityId Limbed(const Vec3d& local, const Vec3d& velocity, std::span<const Limb> limbs, float gravityScale = 0.0f,
                    const Vec3d& spin = Vec3d::Zero())
    {
        const EntityId crate = Crate(local, velocity, gravityScale);
        Runtime.Entities().TryGet<RigidBody>(crate)->AngularVelocity = Faces.RoomRotation.RotateVector(spin);
        Bodies.SyncBodies(Runtime.Entities(), Partitions);
        Made = GiveLimbs(Physics, BodyOf(crate), limbs);
        return crate;
    }

    Vec3d PlaceOf(PhysicsBodyId body) const { return Physics.GetBodyTransform(body).Position; }

    // In front of the door of the end that the crate is in.
    float LeastInFront(EntityId crate)
    {
        const ApertureFrame& frame = Crossings(crate) % 2 == 0 ? Door().FrameA : Door().FrameB;
        return std::ranges::min(Made.All() | std::views::transform([&](PhysicsBodyId body) {
            return ApertureSignedDistance(frame, PlaceOf(body));
        }));
    }

    void StepUntilCrossed(int mostTicks = 240)
    {
        for (int tick = 0; tick < mostTicks && Crossed() == 0; ++tick)
            Step(1);
    }

    LimbedBody Made;
};
} // namespace

// Without gravity each of them goes on as if the two rooms were one, and no joint is pulled.
TEST(GroupCrossing, EachGoesOnWhereTheMappingPutsIt)
{
    for (const far_places::Facing& facing : Facings())
        for (const float metres : kNear)
            for (const float speed : { 0.7f, 6.0f, 30.0f })
            {
                SCOPED_TRACE(std::string(facing.Name) + " " + std::to_string(metres) + " m out at " + std::to_string(speed));
                LimbedCrates rooms(facing, far_places::PlaceOut(metres, 0));
                const Vec3d velocity(0.0f, 0.0f, speed);
                const EntityId crate = rooms.Limbed(Vec3d(-0.1f, 0.2f, -1.3f), velocity, kBeforeAndBehind);
                std::vector<Vec3d> began;
                for (const PhysicsBodyId body : rooms.Made.All())
                    began.push_back(rooms.PlaceOf(body));
                int ticks = 0;
                for (; ticks < 300 && rooms.Crossed() == 0; ++ticks)
                    rooms.Step(1);
                ASSERT_EQ(rooms.Crossings(crate), 1u);
                rooms.Step(5);
                ticks += 5;

                const Transform3f& through = rooms.Door().AToB;
                const Vec3d moving = facing.RoomRotation.RotateVector(velocity);
                const float off = metres == 0.0f ? 2e-3f : 2e-2f;
                for (std::size_t body = 0; body < began.size(); ++body)
                {
                    const PhysicsBodyId id = rooms.Made.All()[body];
                    const Vec3d flown = began[body] + moving * (kDt * static_cast<float>(ticks));
                    EXPECT_LT(Vec3d::Distance(rooms.PlaceOf(id), through.TransformPoint(flown)), off) << body;
                    EXPECT_LT((rooms.Physics.GetLinearVelocity(id) - through.Rotation.RotateVector(moving)).Magnitude(),
                              1e-2f * speed)
                        << body;
                }
                EXPECT_LT(rooms.Made.WidestJoint(rooms.Physics), metres == 0.0f ? 1e-3f : 5e-3f);
            }
}

TEST(GroupCrossing, ItCrossesAsItsLeaderDoesAndStandsInTheOpeningUntilAllOfItIsOut)
{
    LimbedCrates rooms(FacingNamed("WallToWall"));
    const EntityId crate = rooms.Limbed(Vec3d(0.0f, 0.0f, -1.0f), Vec3d(0.0f, 0.0f, 1.0f), kBeforeAndBehind);
    const ApertureFrame room = rooms.Door().FrameA;
    bool limbWentFirst = false;
    while (rooms.Crossed() == 0 && rooms.InFrontOfTheRoomDoor(crate) > 0.0f)
    {
        limbWentFirst |= ApertureSignedDistance(room, rooms.PlaceOf(rooms.Made.Limbs[0])) < -0.3f;
        rooms.Step(1);
    }
    EXPECT_TRUE(limbWentFirst);
    ASSERT_EQ(rooms.Crossed(), 1u);
    while (rooms.LeastInFront(crate) < 0.1f)
    {
        ASSERT_NE(rooms.AtApertures.OpeningOf(crate), nullptr) << "one is still on its way out";
        rooms.Step(1);
        ASSERT_NEAR(rooms.VelocityOf(crate).Magnitude(), 1.0f, 0.02f);
    }
    rooms.Step(60);
    EXPECT_EQ(rooms.AtApertures.OpeningOf(crate), nullptr);
    EXPECT_EQ(rooms.AtApertures.PutInFront(), 0u);
}

// Each joint carries a steady load, which the link turns.
TEST(GroupCrossing, OneThatTurnsHoldsTogetherAsItWouldWithNoDoor)
{
    const std::array wide{ Limb{ .At = Vec3d(0.5f, 0.0f, 0.0f) }, Limb{ .At = Vec3d(-0.5f, 0.0f, 0.0f) } };
    for (const far_places::Facing& facing : Facings())
    {
        SCOPED_TRACE(facing.Name);
        const Vec3d velocity(0.0f, 0.0f, 2.0f);
        const Vec3d spin(0.0f, 0.0f, 8.0f);
        LimbedCrates open(facing);
        LimbedCrates rooms(facing);
        const Vec3d clear = Vec3d(0.0f, 0.0f, -100.0f);
        (void)open.Limbed(clear + Vec3d(0.0f, 0.0f, -1.0f), velocity, wide, 0.0f, spin);
        const EntityId crate = rooms.Limbed(Vec3d(0.0f, 0.0f, -1.0f), velocity, wide, 0.0f, spin);
        for (int tick = 0; tick < 90; ++tick)
        {
            open.Step(1);
            rooms.Step(1);
            ASSERT_LT(rooms.Made.WidestJoint(rooms.Physics), open.Made.WidestJoint(open.Physics) + 1.0e-3f) << tick;
            const Quatf turn = rooms.Crossings(crate) == 0 ? Quatf::Identity() : rooms.Door().AToB.Rotation;
            for (std::size_t body = 0; body < rooms.Made.All().size(); ++body)
            {
                const Vec3d expected = turn.RotateVector(open.Physics.GetLinearVelocity(open.Made.All()[body]));
                ASSERT_LT((rooms.Physics.GetLinearVelocity(rooms.Made.All()[body]) - expected).Magnitude(), 0.05f)
                    << body << " at " << tick;
            }
        }
        EXPECT_EQ(rooms.Crossings(crate), 1u);
    }
}

TEST(GroupCrossing, ALimbFarAheadOfItsLeaderFindsTheOpening)
{
    LimbedCrates rooms(FacingNamed("WallToWall"));
    const std::array farAhead{ Limb{ .At = Vec3d(0.0f, 0.0f, 4.5f) } };
    const EntityId crate = rooms.Limbed(Vec3d(0.0f, 0.0f, -5.2f), Vec3d(0.0f, 0.0f, 6.0f), farAhead);
    rooms.Step(30);
    EXPECT_LT(rooms.LeastInFront(crate), -1.5f) << "the limb is through while its leader is far off";
    EXPECT_NEAR(rooms.VelocityOf(crate).Magnitude(), 6.0f, 0.05f);
}

TEST(GroupCrossing, TheWallBesideTheOpeningStopsALimb)
{
    LimbedCrates rooms(FacingNamed("WallToWall"));
    const float edge = LinkedRooms::kOpeningHalfExtent;
    const EntityId crate = rooms.Limbed(Vec3d(edge - 0.3f, 0.0f, -0.8f), Vec3d(0.0f, 0.0f, 3.0f), kToOneSide);
    const ApertureFrame room = rooms.Door().FrameA;
    bool touchedTheWall = false;
    for (int tick = 0; tick < 60 && rooms.Crossed() == 0; ++tick)
    {
        rooms.Step(1);
        if (rooms.Crossed() != 0)
            break;
        const Vec3d limb = rooms.PlaceOf(rooms.Made.Limbs[0]);
        if (std::abs(ApertureCoordinates(room, limb).X) < edge + 0.1f)
            continue;
        ASSERT_GT(ApertureSignedDistance(room, limb), 0.1f - 0.03f) << tick;
        touchedTheWall |= ApertureSignedDistance(room, limb) < 0.1f + 0.03f;
    }
    EXPECT_TRUE(touchedTheWall);
    EXPECT_LT(rooms.Made.WidestJoint(rooms.Physics), 0.01f);
    (void)crate;
}

TEST(GroupCrossing, AnEndThatLetsNothingInTurnsAllOfItBack)
{
    LimbedCrates rooms(FacingNamed("WallToWall"), Vec3d::Zero(), DockDirectionBToA);
    const EntityId crate = rooms.Limbed(Vec3d(0.0f, 0.0f, -1.3f), Vec3d(0.0f, 0.0f, 5.0f), kBeforeAndBehind);
    for (int tick = 0; tick < 90; ++tick)
    {
        rooms.Step(1);
        ASSERT_GT(rooms.LeastInFront(crate), 0.1f - 0.03f) << tick;
    }
    EXPECT_EQ(rooms.Crossed(), 0u);
}

TEST(GroupCrossing, ALinkThatGoesPutsAllOfItInFrontOfTheWall)
{
    for (const float from : { -0.3f, -0.6f })
        for (const far_places::Facing& facing : Facings())
        {
            SCOPED_TRACE(std::string(facing.Name) + " from " + std::to_string(from));
            LimbedCrates rooms(facing);
            const std::array far{ Limb{ .At = Vec3d(0.0f, 0.0f, 0.9f) } };
            const EntityId crate = rooms.Limbed(Vec3d(0.0f, 0.0f, -1.2f), Vec3d(0.0f, 0.0f, 1.0f), far);
            const ApertureFrame room = rooms.Door().FrameA;
            while (rooms.InFrontOfTheRoomDoor(crate) > -from)
                rooms.Step(1);
            ASSERT_LT(rooms.LeastInFront(crate), 0.0f);
            rooms.DestroyLinks();
            rooms.Resolve();
            rooms.Step(1);
            const float nearest = ApertureSignedDistance(room, rooms.PlaceOf(rooms.Made.Limbs[0]));
            EXPECT_GT(nearest, 0.1f - 0.03f);
            EXPECT_LT(nearest, 0.4f);
            EXPECT_LT(rooms.Made.WidestJoint(rooms.Physics), 2.0e-3f) << "all of it went the same way";
            rooms.Step(30);
            EXPECT_LT(rooms.VelocityOf(crate).Magnitude(), 1.1f) << "the wall did not throw it";
        }
}

TEST(GroupCrossing, OneTiedToAPlaceInTheWorldMeetsTheWall)
{
    LimbedCrates rooms(FacingNamed("WallToWall"));
    const EntityId crate = rooms.Limbed(Vec3d(0.0f, 0.0f, -1.3f), Vec3d(0.0f, 0.0f, 5.0f), kBeforeAndBehind);
    (void)rooms.Physics.AddDistanceConstraint({ .A = rooms.Made.Limbs[1],
                                                .B = JointEnd::World(),
                                                .AnchorInB = rooms.InTheRoom(Vec3d(0.0f, 0.0f, -2.0f)),
                                                .MaxDistance = 20.0f });
    rooms.Step(60);
    EXPECT_EQ(rooms.Crossed(), 0u);
    EXPECT_GT(rooms.LeastInFront(crate), 0.1f - 0.03f);
}

TEST(GroupCrossing, ALimbThatSticksOutPushesWhatStandsThere)
{
    LimbedCrates rooms(FacingNamed("WallToWall"));
    const EntityId there = rooms.Body(CollisionShape::MakeBox(kCrateHalf),
                                      { rooms.InTheHall(Vec3d(0.0f, 0.0f, -0.4f)), rooms.Faces.HallRotation, Vec3d::One() },
                                      RigidBody{ .Motion = BodyMotion::Dynamic, .Mass = 1.0f, .GravityScale = 0.0f }, kHall);
    const EntityId crate = rooms.Limbed(Vec3d(0.0f, 0.0f, -1.0f), Vec3d(0.0f, 0.0f, 2.0f), kBeforeAndBehind);
    while (rooms.Crossed() == 0 && rooms.InFrontOfTheRoomDoor(crate) > 0.1f)
        rooms.Step(1);
    EXPECT_EQ(rooms.Crossed(), 0u);
    EXPECT_GT(rooms.InFrontOfTheHallDoor(there), 0.5f) << "pushed by the limb, before the rest is through";
}

TEST(GroupCrossing, ALinkThatCarriesGravityTurnsAllOfItInOneTick)
{
    for (const far_places::Facing& facing : Facings())
    {
        SCOPED_TRACE(facing.Name);
        LimbedCrates rooms(facing, Vec3d::Zero(), DockDirectionBoth, LinkGravity::Carried);
        const EntityId crate = rooms.Limbed(Vec3d(0.0f, 0.2f, -1.0f), Vec3d(0.0f, 0.0f, 6.0f), kBeforeAndBehind, 1.0f);
        for (int tick = 0; tick < 40; ++tick)
        {
            rooms.Step(1);
            for (const PhysicsBodyId limb : rooms.Made.Limbs)
                ASSERT_EQ(rooms.Physics.GetUp(limb), rooms.UpOfBody(crate)) << tick;
        }
        ASSERT_EQ(rooms.Crossings(crate), 1u);
        const Vec3d turned = rooms.Door().AToB.Rotation.RotateVector(Vec3d::Up());
        EXPECT_LT((rooms.UpOfBody(crate) - turned).Magnitude(), 5.0e-3f);
        EXPECT_LT(rooms.Made.WidestJoint(rooms.Physics), 1.0e-3f) << "they fall together";
    }
}

TEST(GroupCrossing, WhoeverGoesAndReturnsIsWholeAfterManyPasses)
{
    LimbedCrates rooms(FacingNamed("FloorToFloor"));
    const EntityId crate = rooms.Limbed(Vec3d(0.0f, 0.0f, -2.0f), Vec3d::Zero(), kBeforeAndBehind, 1.0f);
    float widest = 0.0f;
    for (int tick = 0; tick < 2000; ++tick)
    {
        rooms.Step(1);
        widest = std::max(widest, rooms.Made.WidestJoint(rooms.Physics));
    }
    EXPECT_GT(rooms.Crossings(crate), 10u);
    EXPECT_LT(widest, 0.01f);
}

TEST(GroupCrossing, AgainFromTheStartEveryTickIsTheSame)
{
    const auto run = [] {
        LimbedCrates rooms(FacingNamed("Tilted"), Vec3d::Zero(), DockDirectionBoth, LinkGravity::Carried);
        rooms.AddFloors();
        (void)rooms.Limbed(Vec3d(0.0f, 0.2f, -1.2f), Vec3d(0.3f, 0.0f, 4.0f), kBeforeAndBehind, 1.0f, Vec3d(1.0f, 2.0f, 0.5f));
        std::vector<Vec3d> places;
        for (int tick = 0; tick < 200; ++tick)
        {
            rooms.Step(1);
            for (const PhysicsBodyId body : rooms.Made.All())
                places.push_back(rooms.PlaceOf(body));
        }
        EXPECT_GE(rooms.Crossed(), 1u);
        return places;
    };
    EXPECT_EQ(run(), run());
}
