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
using far_places::Facing;
using far_places::Offset;
using far_places::OffsetFrom;
using far_places::PlaceOut;

namespace
{
    constexpr float kBall = 0.05f;
    constexpr float kReach = 30.0f;
    constexpr float kBoom = 6.0f;

    struct Line
    {
        Vec3d From;
        Vec3d Direction;
    };

    // Into the room's opening, clear of its edge by more than the ball, from up to two metres out.
    std::vector<Line> LinesIntoTheOpening(int count)
    {
        std::mt19937 random(7);
        std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
        std::vector<Line> lines;
        for (int line = 0; line < count; ++line)
        {
            const Vec3d from(unit(random) * 2.0f, unit(random) * 2.0f, -0.05f - 2.0f * std::abs(unit(random)));
            const Vec3d to(unit(random) * 1.4f, unit(random) * 1.4f, 0.0f);
            lines.push_back({ from, (to - from).Normalized() });
        }
        return lines;
    }

    // Distances along the path; a line that met nothing, or never went through, has none.
    struct Answers
    {
        std::optional<double> Ray;
        std::optional<double> Sweep;
        std::optional<Offset> Boom;
    };

    struct QueriedRooms : LinkedRooms
    {
        QueriedRooms(const Facing& facing, const Vec3d& roomAt, const Vec3d& hallAt)
            : LinkedRooms(facing, roomAt, hallAt)
        {
            AddSolidBox(InTheHall(Vec3d(0.0f, 0.0f, -4.0f)), Vec3d(3.0f, 3.0f, 0.25f), facing.Hall);
            (void)Sets.BuildPending();
        }

        Answers Ask(const Line& line)
        {
            const PhysicsQueries queries(Physics);
            const std::span<const ResolvedLink> links = ActiveLinksOf(Runtime.Entities());
            const Vec3d from = InTheRoom(line.From);
            const Vec3d direction = Faces.Room.RotateVector(line.Direction);
            Answers answers;
            const LinkedRaycastHit ray = RaycastThroughLinks(queries, links, &Sets, from, direction, kReach, {});
            if (ray.Hit.Hit && ray.Through)
                answers.Ray = ray.Hit.Distance;
            const LinkedSweepHit sweep =
                SweepShapeThroughLinks(queries, links, &Sets, CollisionShape::MakeSphere(kBall), from,
                                       Quatf::Identity(), direction, kReach, {});
            if (sweep.Hit.Hit && sweep.Through)
                answers.Sweep = sweep.Hit.Fraction * kReach;
            if (const auto boom = ContinueThroughLinks(links, from, from + direction * kBoom, LinkEntry::Sight))
                answers.Boom = OffsetFrom(HallDoor, boom->End);
            return answers;
        }
    };

    struct FarLinkedQuery : ::testing::TestWithParam<Facing>
    {
    };
}

// The tolerances are four times what was measured at 8 km.
TEST_P(FarLinkedQuery, RaysBallsAndBoomsEndWhereTheyDoAtTheOrigin)
{
    const std::vector<Line> lines = LinesIntoTheOpening(400);
    QueriedRooms atTheOrigin(GetParam(), Vec3d::Zero(), Vec3d::Zero());
    std::vector<Answers> expected;
    for (const Line& line : lines)
        expected.push_back(atTheOrigin.Ask(line));
    for (const float metres : { 200.0f, 2000.0f, 4000.0f, 8000.0f })
    {
        const Vec3d out = PlaceOut(metres, 1);
        QueriedRooms rooms(GetParam(), out, -out);
        for (std::size_t index = 0; index < lines.size(); ++index)
        {
            const std::string what = std::format("line {}, {} m out", index, metres);
            const Answers& near = expected[index];
            const Answers far = rooms.Ask(lines[index]);
            ASSERT_EQ(far.Ray.has_value(), near.Ray.has_value()) << what;
            ASSERT_EQ(far.Sweep.has_value(), near.Sweep.has_value()) << what;
            ASSERT_TRUE(far.Boom && near.Boom) << what;
            EXPECT_NEAR(far.Ray.value_or(0.0), near.Ray.value_or(0.0), 0.01) << what;
            EXPECT_NEAR(far.Sweep.value_or(0.0), near.Sweep.value_or(0.0), 0.08) << what;
            EXPECT_LT(far.Boom->DistanceTo(*near.Boom), 0.01) << what;
        }
    }
}

TEST_P(FarLinkedQuery, TheWallIsOpenInsideTheOpeningAndSolidRoundIt)
{
    constexpr float fromTheWall = 0.5f;
    constexpr float withinMetresOfTheEdge = 0.003f;
    for (const float metres : { 0.0f, 4000.0f, 8000.0f })
    {
        const Vec3d out = PlaceOut(metres, 2);
        LinkedRooms rooms(GetParam(), out, -out);
        (void)rooms.Sets.BuildPending();
        const std::optional<StaticCollisionSource> opening = rooms.Sets.Find({ kDoor, DockSide::A });
        ASSERT_TRUE(opening) << metres;
        PhysicsQueryFilter filter;
        filter.StaticCollision = *opening;
        const auto hitsTheWall = [&](float across, float up) {
            const RaycastHit hit = PhysicsQueries(rooms.Physics)
                                       .Raycast(rooms.InTheRoom(Vec3d(across, up, -fromTheWall)),
                                                GetParam().Room.RotateVector(Vec3d::Backward()),
                                                fromTheWall + 0.4f, filter);
            return hit.Hit && std::abs(hit.Distance - fromTheWall) < 0.002f;
        };
        const float inside = LinkedRooms::kMouth - withinMetresOfTheEdge;
        const float outside = LinkedRooms::kMouth + withinMetresOfTheEdge;
        for (float along = -1.4f; along < 1.45f; along += 0.1f)
            for (const float side : { -1.0f, 1.0f })
            {
                EXPECT_FALSE(hitsTheWall(inside * side, along)) << metres << " m out, " << along;
                EXPECT_FALSE(hitsTheWall(along, inside * side)) << metres << " m out, " << along;
                EXPECT_TRUE(hitsTheWall(outside * side, along)) << metres << " m out, " << along;
                EXPECT_TRUE(hitsTheWall(along, outside * side)) << metres << " m out, " << along;
            }
    }
}

INSTANTIATE_TEST_SUITE_P(EveryWayUp, FarLinkedQuery, ::testing::ValuesIn(far_places::Facings()),
                         [](const auto& facing) { return std::string(facing.param.Name); });
