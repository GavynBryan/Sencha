#include "overlay/HearingMarks.h"

#include "../support/AcousticBaking.h"

#include <gameplay_tags/GameplayTagRegistry.h>
#include <physics/components/Collider.h>
#include <spatial/acoustic/AcousticMaterials.h>
#include <spatial/acoustic/AcousticQuery.h>
#include <spatial/acoustic/ZoneAcoustics.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

using namespace WalledRooms;

namespace
{
class HearingMarksTest : public ::testing::Test
{
protected:
    void PutRooms(std::span<const Hole> holes) { Put(TwoRooms(holes)); }

    void Put(const Level& level)
    {
        const std::string surfaces[] = { "surface.brick" };
        ASSERT_TRUE(Surfaces.RegisterTag(surfaces[0]).has_value());
        LoadedAcousticZone loaded{
            .Zone = Bake(level).Zone, .SurfaceTags = FindTags(&Surfaces, surfaces), .Ways = {}, .Joins = {}
        };
        std::ranges::fill(loaded.Zone.SurfaceMaterials, std::uint8_t{ 0 });
        Zones.Put(ZoneId{ 1 }, std::move(loaded), {});
    }

    HearingMarks Marks(const Vec3d& here, const Vec3d& sound)
    {
        Query.StandAt(Zones, here);
        return MarkHearing(Query, sound, Surfaces, Materials);
    }

    AcousticZones Zones;
    GameplayTagRegistry Surfaces;
    AcousticMaterials Materials;
    AcousticQuery Query;
};

const LabelRequest* LabelWith(const HearingMarks& marks, std::string_view text)
{
    const auto found = std::ranges::find_if(marks.Labels, [text](const LabelRequest& label)
                                            { return label.Text.find(text) != std::string::npos; });
    return found != marks.Labels.end() ? &*found : nullptr;
}
} // namespace

TEST_F(HearingMarksTest, AClearLineSaysSoAndNothingElse)
{
    PutRooms(std::array{ kDoor });
    const HearingMarks marks = Marks({ 1.0f, 1.0f, 3.0f }, { 11.0f, 1.0f, 3.0f });
    ASSERT_EQ(marks.Labels.size(), 1u);
    EXPECT_EQ(marks.Labels[0].Text, "Heard clearly, 10.0 m");
    EXPECT_EQ(marks.Lines.size(), 1u);
}

TEST_F(HearingMarksTest, ABlockedSoundShowsTheWallAndTheDoorwayWithWhatEachTakes)
{
    PutRooms(std::array{ kDoor });
    const Vec3d here(3.0f, 1.6f, 5.5f);
    const Vec3d sound(9.2f, 1.6f, 5.5f);
    const HearingMarks marks = Marks(here, sound);
    const LabelRequest* wall = LabelWith(marks, "0.20 m of surface.brick: \xE2\x88\x92" "17 dB");
    ASSERT_NE(wall, nullptr);
    EXPECT_NEAR(wall->World.X, kRoom + kWall * 0.5f, 0.02f);
    EXPECT_NEAR(wall->World.Z, 5.5f, 0.02f);
    const LabelRequest* doorway = LabelWith(marks, "turns in ");
    ASSERT_NE(doorway, nullptr);
    EXPECT_LT(doorway->World.Z, 3.6f);
    const LabelRequest* whole = LabelWith(marks, "quieter than in the clear");
    ASSERT_NE(whole, nullptr);
    EXPECT_EQ(whole->World, sound);
    // To the wall, through it and on; then to the doorway and on.
    EXPECT_EQ(marks.Lines.size(), 5u);

    std::vector<std::string> errors;
    Materials.Declare("", { .Surfaces = { { .Surface = "surface.brick", .DecibelsPerSolid = 40.0f, .DecibelsPerMetre = 50.0f } } },
                      Surfaces, errors);
    EXPECT_NE(LabelWith(Marks(here, sound), "0.20 m of surface.brick: \xE2\x88\x92" "50 dB"), nullptr);
}

TEST_F(HearingMarksTest, BehindSomethingInTheSameRoomSaysWhatThatTakes)
{
    Level level;
    AddShell(level, { 10.0f, kHeight, 10.0f });
    level.AddSolid({ 4.6f, 0.0f, 4.6f }, { 5.4f, kHeight, 5.4f });
    Put(level);
    const HearingMarks marks = Marks({ 2.0f, 1.6f, 5.0f }, { 8.0f, 1.6f, 5.0f });
    EXPECT_NE(LabelWith(marks, "for being behind it: \xE2\x88\x92" "4 dB"), nullptr);
}

TEST_F(HearingMarksTest, OutsideWhatWasCookedItSaysSoAndDrawsNothing)
{
    PutRooms(std::array{ kDoor });
    const Vec3d inside(3.0f, 1.6f, 3.0f);
    const Vec3d outside(30.0f, 1.6f, 3.0f);
    const HearingMarks ofSound = Marks(inside, outside);
    EXPECT_TRUE(ofSound.Lines.empty());
    EXPECT_NE(LabelWith(ofSound, "the sound is outside"), nullptr);
    EXPECT_NE(LabelWith(Marks(outside, inside), "the listener is outside"), nullptr);
}

TEST_F(HearingMarksTest, ASoundWithNoWayRoundSaysWhy)
{
    Level level = TwoRooms({});
    level.AddSolid({ 8.0f, 0.0f, 0.0f }, { 12.0f, kHeight, 6.0f });
    Put(level);
    EXPECT_NE(LabelWith(Marks({ 3.0f, 1.6f, 3.0f }, { 7.0f, 1.6f, 3.0f }), "No way round"), nullptr);
    const Vec3d deep(10.0f, 1.6f, 3.0f);
    EXPECT_NE(LabelWith(Marks({ 3.0f, 1.6f, 3.0f }, deep), "The sound is inside something solid"), nullptr);
    EXPECT_NE(LabelWith(Marks(deep, { 3.0f, 1.6f, 3.0f }), "The listener is inside something solid"), nullptr);
}

TEST_F(HearingMarksTest, AnAcousticEdgeSaysWhatItTakes)
{
    PutRooms(std::array{ kDoor });
    const Vec3d here(1.0f, 1.0f, 3.0f);
    const Vec3d sound(11.0f, 1.0f, 3.0f);
    Transform3f place = Transform3f::Identity();
    place.Position = sound;
    const Collider sensor{ .Shape = CollisionShape::MakeBox({ 1.0f, 1.0f, 1.0f }), .IsTrigger = true };
    Zones.Volumes.Add(AcousticEdge{ .Decibels = 12.0f }, sensor, place);
    const HearingMarks clearLine = Marks(here, sound);
    EXPECT_NE(LabelWith(clearLine, "acoustic edges take: \xE2\x88\x92" "12 dB"), nullptr);
    EXPECT_NE(LabelWith(clearLine, "12 dB quieter than in the clear, highs 18 dB"), nullptr);
    EXPECT_EQ(LabelWith(clearLine, "No way round"), nullptr);

    Zones.Volumes.Clear();
    Zones.Volumes.Add(AcousticEdge{ .Decibels = -12.0f }, sensor, place);
    EXPECT_NE(LabelWith(Marks(here, sound), "acoustic edges give back up to 12 dB"), nullptr);
    EXPECT_NE(LabelWith(Marks(here, sound), "Heard clearly"), nullptr);
}

TEST_F(HearingMarksTest, WhatAnEdgeTakesIsNotSaidToBeForBeingBehindSomething)
{
    Level level;
    AddShell(level, { 10.0f, kHeight, 10.0f });
    level.AddSolid({ 4.6f, 0.0f, 4.6f }, { 5.4f, kHeight, 5.4f });
    Put(level);
    const Vec3d sound(8.0f, 1.6f, 5.0f);
    Transform3f place = Transform3f::Identity();
    place.Position = sound;
    Zones.Volumes.Add(AcousticEdge{ .Decibels = 12.0f },
                      { .Shape = CollisionShape::MakeBox({ 1.0f, 1.0f, 1.0f }), .IsTrigger = true }, place);
    const HearingMarks marks = Marks({ 2.0f, 1.6f, 5.0f }, sound);
    EXPECT_NE(LabelWith(marks, "for being behind it: \xE2\x88\x92" "4 dB"), nullptr);
    EXPECT_NE(LabelWith(marks, "acoustic edges take: \xE2\x88\x92" "12 dB"), nullptr);
}
