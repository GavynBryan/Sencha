#include "WorkspaceFixture.h"

#include "document/WorldMap.h"
#include "workspace/WorldMapDrawing.h"

#include <gtest/gtest.h>

// The world from above, fitted into the content: each zone with bounds is a
// plate at its footprint, north up, keeping the world's shape; the zone the
// camera is in and the one being edited are marked, and a point on the map
// names the zone under it.
namespace
{
class WorldMapTest : public WorkspaceTest
{
protected:
    void SetUp() override
    {
        WorkspaceTest::SetUp();
        First = Workspace.World.FocusZone();
        Second = AddSecondZone();
        Bound(First, Aabb3d{ Vec3d(0.0f, 0.0f, 0.0f), Vec3d(10.0f, 4.0f, 10.0f) });
        Bound(Second, Aabb3d{ Vec3d(10.0f, 0.0f, 0.0f), Vec3d(30.0f, 4.0f, 10.0f) });
    }

    void Bound(ZoneId zone, Aabb3d bounds)
    {
        for (ZoneHeader& header : Workspace.World.Manifest().Zones)
            if (header.Id == zone)
            {
                header.Bounds = bounds;
                header.BoundsOverridden = true;
            }
    }

    [[nodiscard]] const WorldMapZone& ZoneOf(const WorldMap& map, ZoneId id) const
    {
        return *std::ranges::find(map.Zones, id, &WorldMapZone::Id);
    }

    [[nodiscard]] WorldMap Lay(std::optional<Vec3d> camera = {}, std::span<const ZoneId> problems = {}) const
    {
        return LayOutWorldMap(Workspace.World, {},
                              { .Area = Rect2d(20.0f, 20.0f, 560.0f, 360.0f), .MinimumPlate = 12.0f,
                                .Camera = camera, .Problems = problems });
    }

    ZoneId First{};
    ZoneId Second{};
};
} // namespace

TEST_F(WorldMapTest, ZonesArePlatesAtTheirFootprintKeepingTheWorldsShape)
{
    const WorldMap map = Lay();
    ASSERT_EQ(map.Zones.size(), 2u);
    const Rect2d first = ZoneOf(map, First).Plate;
    const Rect2d second = ZoneOf(map, Second).Plate;
    EXPECT_LT(first.Max().X, second.Min().X + 0.5f) << "east of the first, the second is to its right";
    EXPECT_NEAR(second.Width() / first.Width(), 2.0f, 0.01f) << "one scale for the whole world";
    EXPECT_NEAR(first.Width(), first.Height(), 0.5f) << "a square zone stays square";
    EXPECT_NEAR(first.Min().X - 20.0f, 600.0f - 20.0f - second.Max().X, 0.5f) << "the world is centred";
    EXPECT_GE(first.Min().X, 20.0f);
    EXPECT_LE(second.Max().X, 580.0f);
}

TEST_F(WorldMapTest, WhatIsEditedWhereTheCameraIsAndWhatIsWrongAreMarked)
{
    const ZoneId problems[] = { Second };
    const WorldMap map = Lay(Vec3d(5.0f, 2.0f, 5.0f), problems);
    EXPECT_EQ(ZoneOf(map, First).State, WorldMapZoneState::Focus);
    EXPECT_EQ(ZoneOf(map, Second).State, WorldMapZoneState::Open);
    EXPECT_TRUE(ZoneOf(map, First).Here);
    EXPECT_FALSE(ZoneOf(map, Second).Here);
    EXPECT_TRUE(ZoneOf(map, Second).Problem);
    ASSERT_TRUE(map.Camera.has_value());
    EXPECT_TRUE(ZoneOf(map, First).Plate.Contains(*map.Camera));
}

TEST_F(WorldMapTest, APointNamesTheZoneUnderItAndAZoneWithoutBoundsHasNoPlace)
{
    const WorldMap map = Lay();
    EXPECT_EQ(ZoneAt(map, ZoneOf(map, Second).Plate.Center()), Second);
    EXPECT_EQ(ZoneAt(map, Vec2d(1.0f, 1.0f)), std::nullopt);

    Bound(Second, Aabb3d{});
    const WorldMap unbounded = Lay();
    EXPECT_EQ(unbounded.Zones.size(), 1u);
    EXPECT_EQ(unbounded.Unplaced, 1u);
}

TEST_F(WorldMapTest, IsDrawnWithEachZonesStateAndTheOneUnderThePointerLit)
{
    const ZoneId problems[] = { Second };
    const WorldMap map = Lay(Vec3d(5.0f, 2.0f, 5.0f), problems);
    const MapDrawing drawing = DrawWorldMap(map, Rect2d(0.0f, 0.0f, 600.0f, 400.0f), 1.0f, "World", Second);
    std::vector<MapTone> tones;
    std::vector<std::string> texts;
    for (const MapMark& mark : drawing.Plates)
    {
        if (mark.Kind == MapMarkKind::Plate)
            tones.push_back(mark.Tone);
        else
            texts.push_back(mark.Text);
    }
    EXPECT_EQ(tones, (std::vector<MapTone>{ MapTone::Live, MapTone::Failed }));
    for (const char* text : { "editing", "camera", "open", "has problems" })
        EXPECT_NE(std::ranges::find(texts, text), texts.end()) << text;
    EXPECT_EQ(std::ranges::count_if(drawing.Plates, &MapMark::Hot), 1);
    ASSERT_EQ(drawing.Over.size(), 1u) << "the camera";
}

TEST_F(WorldMapTest, AOneWayLinkHasAnArrowOnTheSideItLeadsTo)
{
    WorldMap map;
    map.Links = { { .From = { 0.0f, 0.0f }, .To = { 100.0f, 0.0f } },
                  { .From = { 0.0f, 50.0f }, .To = { 100.0f, 50.0f }, .AToB = false } };
    const MapDrawing drawing = DrawWorldMap(map, Rect2d(0.0f, 0.0f, 600.0f, 400.0f), 1.0f, "World", std::nullopt);
    ASSERT_EQ(drawing.Lines.size(), 3u);
    const MapLine& headed = drawing.Lines[1];
    EXPECT_GT(headed.Head, 0.0f);
    EXPECT_EQ(headed.Points.front(), Vec2d(100.0f, 50.0f));
    EXPECT_LT(headed.Points.back().X, 50.0f);
    EXPECT_EQ(drawing.Lines[2].Points, (std::vector<Vec2d>{ headed.Points.back(), Vec2d(0.0f, 50.0f) }))
        << "the rest of the way, and none of it drawn twice";
}
