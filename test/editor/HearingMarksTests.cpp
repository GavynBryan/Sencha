#include "overlay/HearingMarks.h"

#include "../support/AcousticBaking.h"

#include <gameplay_tags/GameplayTagRegistry.h>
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
    void PutRooms(std::span<const Hole> holes)
    {
        const std::string surfaces[] = { "surface.brick" };
        ASSERT_TRUE(Surfaces.RegisterTag(surfaces[0]).has_value());
        LoadedAcousticZone loaded{
            .Zone = Bake(TwoRooms(holes)).Zone, .SurfaceTags = FindTags(&Surfaces, surfaces), .Ways = {}, .Joins = {}
        };
        std::ranges::fill(loaded.Zone.SurfaceMaterials, std::uint8_t{ 0 });
        Zones.Put(ZoneId{ 1 }, std::move(loaded), {});
    }

    HearingMarks Marks(const Vec3d& here, const Vec3d& sound)
    {
        Query.StandAt(Zones, here);
        return MarkHearing(Query, sound, Surfaces);
    }

    AcousticZones Zones;
    GameplayTagRegistry Surfaces;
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
    const LabelRequest* doorway = LabelWith(marks, "turns in 2.1 m");
    ASSERT_NE(doorway, nullptr);
    EXPECT_LT(doorway->World.Z, 3.6f);
    const LabelRequest* whole = LabelWith(marks, "quieter than in the clear");
    ASSERT_NE(whole, nullptr);
    EXPECT_EQ(whole->World, sound);
    // To the wall, through it and on; then to the doorway and on.
    EXPECT_EQ(marks.Lines.size(), 5u);
}

TEST_F(HearingMarksTest, ASoundWithNoWayRoundSaysWhy)
{
    PutRooms({});
    EXPECT_NE(LabelWith(Marks({ 3.0f, 1.6f, 3.0f }, { 9.0f, 1.6f, 3.0f }), "No way round"), nullptr);
    const Vec3d under(9.0f, -2.0f, 3.0f);
    EXPECT_NE(LabelWith(Marks({ 3.0f, 1.6f, 3.0f }, under), "The sound is inside something solid"), nullptr);
    EXPECT_NE(LabelWith(Marks(under, { 3.0f, 1.6f, 3.0f }), "The listener is inside something solid"), nullptr);
}
