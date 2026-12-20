// Rays, swept balls, camera booms and the cut in a wall far from the world's origin, each against
// the same one at the origin (docs/zone/links.md, "Far from the world's origin").

#include "LinkedRooms.h"

#include <physics/LinkedPhysicsQueries.h>
#include <physics/PhysicsQueries.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <random>
#include <string>
#include <vector>

using namespace LinkCrossingTest;
using far_places::Displacement;
using far_places::DisplacementFrom;
using far_places::Facing;
using far_places::HallDoorBeside;
using far_places::PlaceOut;

namespace
{
    constexpr float kBallRadiusMetres = 0.05f;
    constexpr float kReachMetres = 30.0f;
    constexpr float kBoomLengthMetres = 6.0f;

    // Each four times the largest difference measured at 8 km, in metres.
    constexpr double kRayTolerance = 0.01;
    constexpr double kSweepTolerance = 0.08;
    constexpr double kBoomTolerance = 0.01;

    struct Line
    {
        Vec3d From;
        Vec3d Direction;
    };

    // Into the room's opening, clear of its edge by more than the ball, from up to two metres out.
    std::vector<Line> LinesIntoTheOpening(int count)
    {
        std::mt19937 random(7);
        std::uniform_real_distribution<float> minusOneToOne(-1.0f, 1.0f);
        std::vector<Line> lines;
        for (int line = 0; line < count; ++line)
        {
            const Vec3d from(minusOneToOne(random) * 2.0f, minusOneToOne(random) * 2.0f,
                             -0.05f - 2.0f * std::abs(minusOneToOne(random)));
            const Vec3d to(minusOneToOne(random) * 1.4f, minusOneToOne(random) * 1.4f, 0.0f);
            lines.push_back({ from, (to - from).Normalized() });
        }
        return lines;
    }

    // Distances along the path; a line that met nothing, or never went through, has none.
    struct Answers
    {
        std::optional<double> Ray;
        std::optional<double> Sweep;
        std::optional<Displacement> Boom;
    };

    struct QueriedRooms : LinkedRooms
    {
        QueriedRooms(const Facing& facing, const Vec3d& roomDoor, const Vec3d& hallDoor)
            : LinkedRooms(facing, roomDoor, hallDoor)
        {
            AddSolidBox(InTheHall(Vec3d(0.0f, 0.0f, -4.0f)), Vec3d(3.0f, 3.0f, 0.25f), facing.HallRotation);
            (void)Sets.BuildPending();
        }

        Answers Ask(const Line& line)
        {
            const PhysicsQueries queries(Physics);
            const std::span<const ResolvedLink> links = ActiveLinksOf(Runtime.Entities());
            const Vec3d from = InTheRoom(line.From);
            const Vec3d direction = Faces.RoomRotation.RotateVector(line.Direction);
            Answers answers;
            const LinkedRaycastHit ray = RaycastThroughLinks(queries, links, &Sets, from, direction, kReachMetres, {});
            if (ray.Hit.Hit && ray.Through)
                answers.Ray = ray.Hit.Distance;
            const LinkedSweepHit sweep =
                SweepShapeThroughLinks(queries, links, &Sets, CollisionShape::MakeSphere(kBallRadiusMetres), from,
                                       Quatf::Identity(), direction, kReachMetres, {});
            if (sweep.Hit.Hit && sweep.Through)
                answers.Sweep = sweep.Hit.Fraction * kReachMetres;
            if (const auto boom = ContinueThroughLinks(links, from, from + direction * kBoomLengthMetres, LinkEntry::Sight))
                answers.Boom = DisplacementFrom(HallDoor, boom->End);
            return answers;
        }
    };

    struct FarLinkedQuery : ::testing::TestWithParam<Facing>
    {
    };
}

TEST_P(FarLinkedQuery, RaysBallsAndBoomsEndWhereTheyDoAtTheOrigin)
{
    const std::vector<Line> lines = LinesIntoTheOpening(400);
    QueriedRooms atTheOrigin(GetParam(), Vec3d::Zero(), HallDoorBeside(Vec3d::Zero()));
    std::vector<Answers> expected;
    for (const Line& line : lines)
        expected.push_back(atTheOrigin.Ask(line));
    for (const float metres : { 200.0f, 2000.0f, 4000.0f, 8000.0f })
    {
        const Vec3d roomDoor = PlaceOut(metres, 1);
        QueriedRooms rooms(GetParam(), roomDoor, HallDoorBeside(-roomDoor));
        for (std::size_t index = 0; index < lines.size(); ++index)
        {
            const std::string what = std::format("line {}, {} m out", index, metres);
            const Answers& answerAtTheOrigin = expected[index];
            const Answers farOut = rooms.Ask(lines[index]);
            ASSERT_EQ(farOut.Ray.has_value(), answerAtTheOrigin.Ray.has_value()) << what;
            ASSERT_EQ(farOut.Sweep.has_value(), answerAtTheOrigin.Sweep.has_value()) << what;
            ASSERT_TRUE(farOut.Boom && answerAtTheOrigin.Boom) << what;
            EXPECT_NEAR(farOut.Ray.value_or(0.0), answerAtTheOrigin.Ray.value_or(0.0), kRayTolerance) << what;
            EXPECT_NEAR(farOut.Sweep.value_or(0.0), answerAtTheOrigin.Sweep.value_or(0.0), kSweepTolerance) << what;
            EXPECT_LT(farOut.Boom->DistanceTo(*answerAtTheOrigin.Boom), kBoomTolerance) << what;
        }
    }
}

TEST_P(FarLinkedQuery, TheWallIsOpenInsideTheOpeningAndSolidRoundIt)
{
    constexpr float fromTheWall = 0.5f;
    constexpr float withinMetresOfTheEdge = 0.003f;
    for (const float metres : { 0.0f, 4000.0f, 8000.0f })
    {
        const Vec3d roomDoor = PlaceOut(metres, 2);
        LinkedRooms rooms(GetParam(), roomDoor, HallDoorBeside(-roomDoor));
        (void)rooms.Sets.BuildPending();
        const std::optional<StaticCollisionSource> opening = rooms.Sets.Find({ kDoor, DockSide::A });
        ASSERT_TRUE(opening) << metres;
        PhysicsQueryFilter filter;
        filter.StaticCollision = *opening;
        const auto hitsTheWall = [&](float right, float up) {
            const RaycastHit hit = PhysicsQueries(rooms.Physics)
                                       .Raycast(rooms.InTheRoom(Vec3d(right, up, -fromTheWall)),
                                                GetParam().RoomRotation.RotateVector(Vec3d::Backward()),
                                                fromTheWall + 0.4f, filter);
            return hit.Hit && std::abs(hit.Distance - fromTheWall) < 0.002f;
        };
        const float inside = LinkedRooms::kOpeningHalfExtent - withinMetresOfTheEdge;
        const float outside = LinkedRooms::kOpeningHalfExtent + withinMetresOfTheEdge;
        for (float alongTheEdge = -1.4f; alongTheEdge < 1.45f; alongTheEdge += 0.1f)
            for (const float side : { -1.0f, 1.0f })
            {
                const std::string what = std::format("{} m out, {} along the edge", metres, alongTheEdge);
                EXPECT_FALSE(hitsTheWall(inside * side, alongTheEdge)) << what;
                EXPECT_FALSE(hitsTheWall(alongTheEdge, inside * side)) << what;
                EXPECT_TRUE(hitsTheWall(outside * side, alongTheEdge)) << what;
                EXPECT_TRUE(hitsTheWall(alongTheEdge, outside * side)) << what;
            }
    }
}

INSTANTIATE_TEST_SUITE_P(EveryWayUp, FarLinkedQuery, ::testing::ValuesIn(far_places::Facings()),
                         [](const auto& facing) { return std::string(facing.param.Name); });
