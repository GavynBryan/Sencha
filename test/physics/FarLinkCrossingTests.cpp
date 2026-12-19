// Characters crossing links as far out as docs/zone/links.md, "Far from the world's origin",
// promises: each journey must go as it goes at the origin.

#include "LinkedRooms.h"

#include <math/PositionSpacing.h>
#include <movement/MovementIntent.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <string>
#include <vector>

using namespace LinkCrossingTest;
using far_places::Facing;
using far_places::Offset;
using far_places::OffsetFrom;
using far_places::PlaceOut;

namespace
{
    constexpr float kMetresWalked = 4.0f;

    struct Step
    {
        // From the opening of the room or hall it is in.
        Offset At;
        std::uint32_t Crossings = 0;
        float Ahead = 0.0f;
    };

    // Velocity in the room door's axes, given what has happened; once across, it is turned through the link.
    using Push = std::function<Vec3d(int tick, const std::vector<Step>& soFar)>;

    struct Journey
    {
        std::string Name;
        Vec3d Start;
        Push Velocity;
        int Ticks = 60;
        std::uint32_t Directions = DockDirectionBoth;
        bool ExitBlocked = false;
        // Metres it may be off by besides rounding.
        double Slack = 0.0;
    };

    struct Outcome
    {
        std::vector<Step> Steps;
        LinkTraversalStats Stats;
    };

    Outcome Travel(const Facing& facing, const Journey& journey, const Vec3d& roomAt, const Vec3d& hallAt)
    {
        LinkedRooms rooms(facing, roomAt, hallAt, journey.Directions);
        if (journey.ExitBlocked)
            (void)AddMovingBox(rooms.Physics, Vec3d(1.0f, 1.0f, 1.0f), rooms.InTheHall(Vec3d(0.0f, 0.0f, -1.0f)));
        const EntityId walker = rooms.Character(rooms.InTheRoom(journey.Start), PersistentStoragePartition);
        Outcome outcome;
        for (int tick = 0; tick < journey.Ticks; ++tick)
        {
            const Vec3d asked = facing.Room.RotateVector(journey.Velocity(tick, outcome.Steps));
            const bool inHall = rooms.Crossings(walker) % 2 == 1;
            rooms.Tick(walker, inHall ? rooms.Door().AToB.Rotation.RotateVector(asked) : asked);
            const bool arrived = rooms.Crossings(walker) % 2 == 1;
            outcome.Steps.push_back({ .At = OffsetFrom(arrived ? rooms.HallDoor : rooms.RoomDoor, rooms.Centre(walker)),
                                      .Crossings = rooms.Crossings(walker),
                                      .Ahead = ApertureSignedDistance(arrived ? rooms.Door().FrameB : rooms.Door().FrameA,
                                                                      rooms.Centre(walker)) });
        }
        outcome.Stats = rooms.Stats();
        return outcome;
    }

    std::vector<Journey> Journeys()
    {
        std::vector<Journey> all;
        for (const float speed : { 0.6f, 4.5f, 20.0f, 49.0f })
            for (const float degrees : { 0.0f, 45.0f })
            {
                const Vec3d heading(std::sin(ToRadians(degrees)), 0.0f, std::cos(ToRadians(degrees)));
                all.push_back({ .Name = std::format("at {} m/s, {} degrees off head on", speed, degrees),
                                .Start = Vec3d(-1.137f * heading.X / heading.Z, 0.1f, -1.137f),
                                .Velocity = [=](int, const auto&) { return heading * speed; },
                                .Ticks = static_cast<int>(kMetresWalked / (speed * kDt)) + 1 });
            }
        // At 60 degrees the edge of the exit holds it back on some ticks, and rounding picks which comes first.
        for (const float speed : { 4.5f, 20.0f })
        {
            const Vec3d heading(0.866f, 0.0f, 0.5f);
            all.push_back({ .Name = std::format("out along the side of the opening at {} m/s", speed),
                            .Start = Vec3d(-0.78f, 0.1f, -1.137f),
                            .Velocity = [=](int, const auto&) { return heading * speed; },
                            .Ticks = static_cast<int>(kMetresWalked / (speed * kDt)) + 1,
                            .Slack = speed * kDt });
        }
        const Push pushThenRestThenLeave = [](int tick, const auto&) {
            return tick < 60 ? Vec3d(0.3f, 0.0f, 3.0f) : tick < 90 ? Vec3d::Zero() : Vec3d(0.0f, 0.0f, -2.0f);
        };
        const Vec3d offCentre(0.05f, 0.1f, -1.2137f);
        all.push_back({ .Name = "held at an exit with something in the way",
                        .Start = offCentre,
                        .Velocity = pushThenRestThenLeave,
                        .Ticks = 120,
                        .ExitBlocked = true });
        all.push_back({ .Name = "refused by an end that lets nothing in",
                        .Start = offCentre,
                        .Velocity = pushThenRestThenLeave,
                        .Ticks = 120,
                        .Directions = DockDirectionBToA });
        all.push_back({ .Name = "backing out half way",
                        .Start = offCentre,
                        .Velocity =
                            [](int, const std::vector<Step>& soFar) {
                                const bool halfIn =
                                    std::ranges::any_of(soFar, [](const Step& step) { return step.Ahead < 0.12f; });
                                return Vec3d(0.2f, 0.0f, halfIn ? -3.0f : 3.0f);
                            },
                        .Ticks = 120 });
        all.push_back({ .Name = "turning back on arrival",
                        .Start = offCentre,
                        .Velocity =
                            [](int, const std::vector<Step>& soFar) {
                                const bool arrived = !soFar.empty() && soFar.back().Crossings > 0;
                                return Vec3d(0.0f, 0.0f, arrived ? -3.0f : 3.0f);
                            },
                        .Ticks = 120 });
        all.push_back({ .Name = "along the rim",
                        .Start = Vec3d(1.0f, 0.1f, -1.2137f),
                        .Velocity = [](int, const auto&) { return Vec3d(0.5f, 0.0f, 3.0f); },
                        .Ticks = 90 });
        return all;
    }

    void ExpectTheSameJourney(const Outcome& near, const Outcome& far, float metres, double slack,
                              const std::string& what)
    {
        EXPECT_EQ(far.Steps.back().Crossings, near.Steps.back().Crossings) << what;
        EXPECT_EQ(far.Stats.Commits, near.Stats.Commits) << what;
        EXPECT_EQ(far.Stats.CentresBehind, near.Stats.CentresBehind) << what;
        EXPECT_EQ(far.Stats.Rescues, near.Stats.Rescues) << what;
        EXPECT_EQ(far.Stats.PutOnRim, near.Stats.PutOnRim) << what;
        for (std::size_t why = 0; why < near.Stats.Refusals.size(); ++why)
            EXPECT_EQ(far.Stats.Refusals[why] > 0, near.Stats.Refusals[why] > 0) << what << ", refusal " << why;
        const double spacing = PositionSpacing(Vec3d(metres, 0.0f, 0.0f));
        bool crossedATickApart = false;
        for (std::size_t tick = 0; tick < near.Steps.size(); ++tick)
        {
            EXPECT_GE(far.Steps[tick].Ahead, 0.0f) << what << ", behind a plane at tick " << tick;
            // Each step rounds, so one may cross a tick sooner; its exit then places it centimetres away,
            // as a start millimetres nearer does at the origin.
            if (far.Steps[tick].Crossings != near.Steps[tick].Crossings)
            {
                crossedATickApart = true;
                continue;
            }
            const double steps = static_cast<double>(tick) + 1.0;
            ASSERT_LT(far.Steps[tick].At.DistanceTo(near.Steps[tick].At),
                      slack + (crossedATickApart ? 0.07 : 0.0) + 0.001 + (16.0 + steps) * spacing)
                << what << ", tick " << tick;
        }
    }

    struct FarLinkCrossing : ::testing::TestWithParam<Facing>
    {
    };
}

TEST_P(FarLinkCrossing, EveryJourneyGoesAsItDoesAtTheOrigin)
{
    for (const Journey& journey : Journeys())
    {
        const Outcome near = Travel(GetParam(), journey, Vec3d::Zero(), Vec3d::Zero());
        for (const float metres : { 200.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f })
        {
            const Vec3d out = PlaceOut(metres, 0);
            ExpectTheSameJourney(near, Travel(GetParam(), journey, out, -out), metres, journey.Slack,
                                 std::format("{}, both ends {} m out", journey.Name, metres));
        }
        ExpectTheSameJourney(near, Travel(GetParam(), journey, PlaceOut(4000.0f, 1), Vec3d::Zero()), 4000.0f,
                             journey.Slack, journey.Name + ", one end 4 km out");
    }
}

// What is left of the tick reaches a second opening: it stops in front of that and goes in next tick.
TEST_P(FarLinkCrossing, ASecondOpeningReachedInTheSameTickIsCrossedOnTheNext)
{
    for (const float metres : { 0.0f, 200.0f, 2000.0f, 4000.0f, 8000.0f })
        for (int which = 0; which < 6; ++which)
            for (const float speed : { 42.0f, 45.0f, 49.0f })
            {
                const Vec3d out = PlaceOut(metres, which);
                LinkedRooms rooms(GetParam(), out, -out);
                rooms.AddWindowFacingTheHallDoor(0.08f);
                const EntityId faller =
                    rooms.Character(rooms.InTheRoom(Vec3d(0.05f, 0.1f, -1.2137f)), PersistentStoragePartition);
                const Vec3d in = GetParam().Room.RotateVector(Vec3d(0.02f, 0.0f, speed));
                for (int tick = 0; tick < 10 && rooms.Crossings(faller) == 0; ++tick)
                    rooms.Tick(faller, in);
                const std::string what = std::format("{} m out, place {}, {} m/s", metres, which, speed);
                ASSERT_EQ(rooms.Stats().DeferredSecondCrossings, 1u) << what;
                rooms.Tick(faller, rooms.Door().AToB.Rotation.RotateVector(in));
                EXPECT_EQ(rooms.Crossings(faller), 2u) << what << ": it went on behind the second opening";
            }
}

INSTANTIATE_TEST_SUITE_P(EveryWayUp, FarLinkCrossing, ::testing::ValuesIn(far_places::Facings()),
                         [](const auto& facing) { return std::string(facing.param.Name); });

namespace
{
    constexpr float kStanding = 0.9f;

    // Two doorways at odd angles, each with a floor level with its lower edge.
    LinkedRooms& WithFloors(LinkedRooms& rooms)
    {
        for (const Vec3d& door : { rooms.RoomDoor, rooms.HallDoor })
            rooms.AddSolidBox(door + Vec3d(0.0f, -LinkedRooms::kMouth - 0.25f, 0.0f), Vec3d(8.0f, 0.25f, 8.0f),
                              Quatf::Identity());
        return rooms;
    }

    const Facing kOddDoorways{ "odd doorways", far_places::Turned(30, 0), far_places::Turned(-50, 0) };
}

TEST(FarLinkWalk, HundredsOfPassesAtFourKilometresNeitherStickNorSinkNorDrift)
{
    constexpr std::uint32_t passes = 400;
    const Vec3d out = PlaceOut(4000.0f, 3);
    LinkedRooms rooms(kOddDoorways, out, -out);
    (void)WithFloors(rooms);
    const float height = kStanding - LinkedRooms::kMouth;
    const EntityId walker =
        rooms.Character(rooms.InTheRoom(Vec3d(0.0f, height + 0.02f, -1.0f)), PersistentStoragePartition);
    const Vec3d down(0.0f, -9.81f * kDt, 0.0f);
    float furthestAcross = 0.0f;
    for (std::uint32_t pass = 0; pass < passes; ++pass)
    {
        const bool inHall = pass % 2 == 1;
        const ApertureFrame& door = inHall ? rooms.Door().FrameB : rooms.Door().FrameA;
        for (int tick = 0; tick < 12; ++tick)
            rooms.Tick(walker, door.Normal * 3.0f + down);
        int ticks = 0;
        while (rooms.Crossings(walker) == pass && ticks++ < 60)
            rooms.Tick(walker, door.Normal * -3.0f + down);
        ASSERT_EQ(rooms.Crossings(walker), pass + 1) << "stuck on pass " << pass;
        const ApertureFrame& arrived = inHall ? rooms.Door().FrameA : rooms.Door().FrameB;
        const Vec2d at = ApertureCoordinates(arrived, rooms.Centre(walker));
        ASSERT_NEAR(at.Y, height, 0.04f) << "off the floor on pass " << pass;
        furthestAcross = std::max(furthestAcross, std::abs(at.X));
    }
    EXPECT_LT(furthestAcross, 0.5f);
    EXPECT_EQ(rooms.Stats().Commits, passes);
    EXPECT_EQ(rooms.Stats().Rescues, 0u);
    EXPECT_EQ(rooms.Stats().CentresBehind, 0u);
}

// What a replay steps and what the physics phase sweeps, and the same journey run again.
TEST(FarLinkWalk, AReplayAtFourKilometresStandsWhereTheLiveTicksStood)
{
    const Vec3d out = PlaceOut(4000.0f, 2);
    LinkedRooms stepped(kOddDoorways, out, -out);
    LinkedRooms bulk(kOddDoorways, out, -out);
    (void)WithFloors(stepped);
    (void)WithFloors(bulk);
    stepped.Movers.RecordSweeps(false);
    const Vec3d start = stepped.InTheRoom(Vec3d(0.2f, kStanding - LinkedRooms::kMouth + 0.02f, -1.0f));
    const EntityId replayed = stepped.Character(start, PersistentStoragePartition);
    const EntityId live = bulk.Character(start, PersistentStoragePartition);
    MovementIntent intent;
    for (std::uint64_t tick = 0; tick < 240; ++tick)
    {
        const bool inHall = stepped.Crossings(replayed) % 2 == 1;
        const ApertureFrame& door = inHall ? stepped.Door().FrameB : stepped.Door().FrameA;
        intent.WishDir = door.Normal * -1.0f;
        StepBothWays(stepped, replayed, bulk, live, intent, tick);
        ASSERT_EQ(stepped.Centre(replayed), bulk.Centre(live)) << "tick " << tick;
        ASSERT_EQ(stepped.Crossings(replayed), bulk.Crossings(live)) << "tick " << tick;
    }
    EXPECT_GE(stepped.Crossings(replayed), 2u);
}
