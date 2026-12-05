#include "NavigationFixture.h"

#include <navigation/DockNavigation.h>
#include <zone/DockRoute.h>
#include <navigation/NavigationQuery.h>
#include <zone/WorldPartitionIndex.h>

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

namespace
{
    constexpr ZoneId kA{ 1 };
    constexpr ZoneId kB{ 2 };
    constexpr ZoneId kC{ 3 };

    // A dock whose plane is x = `x`, crossed from `from` toward +X.
    DockEndpoint DockAt(float x, ZoneId from, ZoneId to, std::uint64_t id = 0x101,
                        DockSide side = DockSide::A, std::uint32_t directions = 3)
    {
        return DockEndpoint{ .Id = DockId{ id }, .OwnerZone = from, .OtherZone = to, .Side = side,
                             .Frame = ApertureFrame{ .Origin = Vec3d{ x, 1.5f, 5.0f }, .Normal = Vec3d{ 1, 0, 0 },
                                                     .Right = Vec3d{ 0, 0, 1 }, .Up = Vec3d{ 0, 1, 0 },
                                                     .HalfExtents = Vec2d{ 1.0f, 1.5f } },
                             .Directions = directions };
    }

    void AddPair(WorldPartitionManifest& manifest, std::uint64_t id, ZoneId a, ZoneId b, std::uint32_t directions = 3)
    {
        for (ZoneHeader& zone : manifest.Zones)
        {
            if (zone.Id == a)
                zone.Docks.push_back(DockAt(0.0f, a, b, id, DockSide::A, directions));
            if (zone.Id == b)
                zone.Docks.push_back(DockAt(0.0f, b, a, id, DockSide::B, directions));
        }
    }

    WorldPartitionManifest Zones(std::initializer_list<ZoneId> ids)
    {
        WorldPartitionManifest manifest;
        for (const ZoneId id : ids)
        {
            ZoneHeader header;
            header.Id = id;
            manifest.Zones.push_back(header);
        }
        return manifest;
    }

    NavTestGeometry FloorFrom(float minX, float maxX)
    {
        NavTestGeometry geometry;
        geometry.AddFloor(minX, 0.0f, maxX, 10.0f);
        return geometry;
    }
}

TEST(DockNavigation, TheFirstDockTowardAZoneIsOnTheWayThroughTheFewestDocks)
{
    WorldPartitionManifest manifest = Zones({ kA, kB, kC });
    AddPair(manifest, 0x101, kA, kB);
    AddPair(manifest, 0x102, kB, kC);
    const WorldPartitionIndex index = WorldPartitionIndex::Build(manifest);

    const DockEndpoint* towardC = FirstDockToward(manifest, index, kA, kC);
    ASSERT_NE(towardC, nullptr);
    EXPECT_EQ(towardC->Id, DockId{ 0x101 });
    EXPECT_EQ(towardC->OwnerZone, kA);
    const DockEndpoint* back = FirstDockToward(manifest, index, kC, kA);
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(back->Id, DockId{ 0x102 });
    EXPECT_EQ(FirstDockToward(manifest, index, kA, kA), nullptr);
    EXPECT_EQ(FirstDockToward(manifest, index, kA, ZoneId{ 9 }), nullptr);
}

TEST(DockNavigation, TheWayTowardAZoneNeverGoesOnIntoAThirdGraphAsDemandNeverDoes)
{
    WorldPartitionManifest manifest = Zones({ kA, kB, kC });
    manifest.Zones[0].Graph = GraphId{ 1 };
    manifest.Zones[1].Graph = GraphId{ 2 };
    manifest.Zones[2].Graph = GraphId{ 3 };
    AddPair(manifest, 0x101, kA, kB);
    AddPair(manifest, 0x102, kB, kC);
    const WorldPartitionIndex index = WorldPartitionIndex::Build(manifest);

    EXPECT_NE(FirstDockToward(manifest, index, kA, kB), nullptr) << "a second graph is one hop away";
    EXPECT_EQ(FirstDockToward(manifest, index, kA, kC), nullptr) << "the way went on into a third graph";
}

TEST(DockNavigation, AOneWayDockIsOnlyAWayItsOwnWay)
{
    WorldPartitionManifest manifest = Zones({ kA, kB });
    constexpr std::uint32_t kAToBOnly = 1u;
    AddPair(manifest, 0x101, kA, kB, kAToBOnly);
    const WorldPartitionIndex index = WorldPartitionIndex::Build(manifest);

    EXPECT_NE(FirstDockToward(manifest, index, kA, kB), nullptr);
    EXPECT_EQ(FirstDockToward(manifest, index, kB, kA), nullptr);
}

TEST(DockNavigation, AMouthIsOnTheZonesOwnSurfaceBesideTheDockAndALandingIsBeyondIt)
{
    NavZoneFixture f;
    const ZoneNavigation here = f.Load(FloorFrom(0.0f, 10.0f));
    NavQueryContext context;
    const NavQueryRequest request = f.Request();
    const DockEndpoint dock = DockAt(10.0f, f.Zone, f.Zone);

    const std::optional<NavLocation> mouth = NavApertureMouth(here, context, request, dock.Frame, NavApertureSides::Both);
    ASSERT_TRUE(mouth.has_value());
    EXPECT_GT(mouth->Position.X, 9.0f) << "the mouth is not against the dock";
    EXPECT_LT(mouth->Position.X, 10.0f) << "the mouth is past the dock's plane";
    EXPECT_NEAR(mouth->Position.Z, 5.0f, 1.75f) << "the mouth is beside the dock, not before it";
    EXPECT_NEAR(mouth->Position.Y, 0.0f, 0.3f);

    const ZoneNavigation beyond = f.Load(FloorFrom(10.0f, 20.0f));
    const std::optional<NavLocation> landing = NavApertureLanding(beyond, context, request, dock.Frame);
    ASSERT_TRUE(landing.has_value());
    EXPECT_GT(landing->Position.X, 10.0f);
    EXPECT_LT(landing->Position.X, 12.0f);
    EXPECT_NEAR(landing->Position.Y, 0.0f, 0.3f) << "the landing is not on the floor below the dock";
}

TEST(DockNavigation, ADockAwayFromEveryPolygonHasNoMouthAndSoHasOneOutsideTheGivenPolygons)
{
    NavZoneFixture f;
    const ZoneNavigation here = f.Load(FloorFrom(0.0f, 10.0f));
    NavQueryContext context;
    const NavQueryRequest request = f.Request();

    EXPECT_FALSE(NavApertureMouth(here, context, request, DockAt(30.0f, f.Zone, f.Zone).Frame, NavApertureSides::Both).has_value());

    const DockEndpoint dock = DockAt(10.0f, f.Zone, f.Zone);
    const std::optional<NavLocation> mouth = NavApertureMouth(here, context, request, dock.Frame, NavApertureSides::Both);
    ASSERT_TRUE(mouth.has_value());
    const std::vector<std::uint64_t> elsewhere{ mouth->Ref + 1000000 };
    EXPECT_FALSE(NavApertureMouth(here, context, request, dock.Frame, NavApertureSides::Both, elsewhere).has_value());
    const std::vector<std::uint64_t> only{ mouth->Ref };
    const std::optional<NavLocation> limited = NavApertureMouth(here, context, request, dock.Frame, NavApertureSides::Both, only);
    ASSERT_TRUE(limited.has_value());
    EXPECT_EQ(limited->Ref, mouth->Ref);
}

TEST(DockNavigation, ALinkApertureIsWalkedIntoFromItsFrontOnly)
{
    NavZoneFixture f;
    const ZoneNavigation here = f.Load(FloorFrom(0.0f, 10.0f));
    NavQueryContext context;
    const NavQueryRequest request = f.Request();
    ApertureFrame facingAway = DockAt(10.0f, f.Zone, f.Zone).Frame;
    ApertureFrame facingFloor = facingAway;
    facingFloor.Normal = Vec3d{ -1, 0, 0 };

    EXPECT_FALSE(NavApertureMouth(here, context, request, facingAway, NavApertureSides::Front).has_value())
        << "the floor is behind the aperture";
    EXPECT_TRUE(NavApertureMouth(here, context, request, facingAway, NavApertureSides::Both).has_value());
    const std::optional<NavLocation> mouth = NavApertureMouth(here, context, request, facingFloor, NavApertureSides::Front);
    ASSERT_TRUE(mouth.has_value());
    EXPECT_LT(mouth->Position.X, 10.0f);
}

TEST(DockNavigation, AnArrivalIsTheLandingForTheTravellersProfileElseAStepPastTheDock)
{
    NavZoneFixture f;
    const ZoneNavigation beyond = f.Load(FloorFrom(10.0f, 20.0f));
    NavQueryContext context;
    const DockEndpoint dock = DockAt(10.0f, f.Zone, f.Zone);

    const NavDockArrivalPoint landed = NavDockArrival(&beyond, context, f.Request(), dock);
    EXPECT_TRUE(landed.OnFloor);
    EXPECT_NEAR(landed.Position.Y, 0.0f, 0.3f);

    NavQueryRequest otherProfile = f.Request();
    otherProfile.Profile = f.Water;
    const NavDockArrivalPoint stepped = NavDockArrival(&beyond, context, otherProfile, dock);
    EXPECT_FALSE(stepped.OnFloor) << "it landed on a profile the zone beyond does not have";
    EXPECT_LT(Vec3d::Distance(stepped.Position, Vec3d{ 11.0f, 1.5f, 5.0f }), 1e-4f);
    EXPECT_FALSE(NavDockArrival(nullptr, context, f.Request(), dock).OnFloor);
}
