// Characters hear round and through what is in the way, by the query the player hears by.

#include "HearingHarness.h"

#include "../../support/AcousticBaking.h"

#include <perception/PerceptionStimuli.h>
#include <physics/components/Collider.h>
#include <spatial/acoustic/ZoneAcoustics.h>

#include <array>
#include <span>
#include <vector>

using namespace WalledRooms;

namespace
{
constexpr ZoneId kHouse{ 1 };
// The wall is between them, and the doorway a metre aside.
constexpr Vec3d kInWest(3.0f, 1.6f, 1.5f);
constexpr Vec3d kInEast(9.2f, 1.6f, 1.5f);
constexpr float kApart = 6.2f;

class HearingBehindWallsTest : public ::testing::Test
{
protected:
    void PutRooms(std::span<const Hole> holes)
    {
        Zones.Put(kHouse, { .Zone = Bake(TwoRooms(holes)).Zone, .SurfaceTags = {}, .Ways = {}, .Joins = {} }, {});
    }

    void Make(const Vec3d& position, float radius)
    {
        ASSERT_TRUE(StagePerceptionStimulus(Harness.Entities, { .Source = Maker, .Position = position, .Radius = radius }));
    }

    // How surely the ear hears a sound that carries so far, or 0 when it does not.
    float Heard(EntityId ear, const Vec3d& position, float radius)
    {
        Make(position, radius);
        Harness.Step();
        const Observation* heard = Harness.Heard(ear, Maker);
        return heard != nullptr ? heard->Confidence : 0.0f;
    }

    const HearingStats& Stats() const { return Harness.System.LastHearingStats(); }

    HearingHarness Harness;
    AcousticZones& Zones = Harness.Entities.AddResource<AcousticZones>();
    EntityId Maker = Harness.Entities.CreateEntity();
};
} // namespace

TEST_F(HearingBehindWallsTest, InTheOpenASoundCarriesAsFarAsItDidWithoutAcoustics)
{
    const EntityId ear = Harness.Ear({ 1.0f, 1.6f, 1.0f });
    const Vec3d sound(5.0f, 1.6f, 1.0f);
    const float before = Heard(ear, sound, 10.0f);
    EXPECT_EQ(Stats().Walks, 0u) << "nothing was baked";
    EXPECT_EQ(Harness.CoverageOf(ear), ScanCoverage::Complete);
    PutRooms({});
    EXPECT_FLOAT_EQ(Heard(ear, sound, 10.0f), before);
    EXPECT_EQ(Stats().Walks, 1u);
    EXPECT_GT(Heard(ear, sound, 4.01f), 0.0f);
    EXPECT_EQ(Heard(ear, sound, 3.99f), 0.0f);
    EXPECT_EQ(Harness.CoverageOf(ear), ScanCoverage::Complete);
}

TEST_F(HearingBehindWallsTest, AWallStopsWhatADoorwayLetsBy)
{
    const EntityId ear = Harness.Ear(kInEast);
    PutRooms({});
    EXPECT_EQ(Heard(ear, kInWest, 12.0f), 0.0f) << "the next room, without a way round";
    EXPECT_GT(Heard(ear, kInWest, 60.0f), 0.0f) << "what is loud enough comes through the wall";
    PutRooms(std::array{ kDoor });
    const float byTheDoorway = Heard(ear, kInWest, 12.0f);
    ASSERT_GT(byTheDoorway, 0.0f);
    EXPECT_LT(byTheDoorway, 1.0f - kApart / 12.0f) << "farther off than it stands";
    EXPECT_EQ(Harness.Heard(ear, Maker)->Position, kInWest) << "where it was made, and not the doorway";
}

TEST_F(HearingBehindWallsTest, AKeenEarFarOffHearsRoundCornersAsFarAsItReaches)
{
    PutRooms(std::array{ kDoor });
    const EntityId near = Harness.Ear({ 2.5f, 1.6f, 1.5f });
    const EntityId keen = Harness.Ear(kInEast, 12.0f);
    EXPECT_GT(Heard(keen, kInWest, 1.0f), 0.0f);
    EXPECT_NE(Harness.Heard(near, Maker), nullptr);
}

TEST_F(HearingBehindWallsTest, AKeenEarHearsThroughMore)
{
    PutRooms({});
    const EntityId keen = Harness.Ear(kInEast, 5.0f);
    EXPECT_GT(Heard(keen, kInWest, 12.0f), 0.0f);
}

TEST_F(HearingBehindWallsTest, AnAcousticEdgeCountsForCharactersToo)
{
    PutRooms(std::array{ kDoor });
    const EntityId ear = Harness.Ear(kInEast);
    ASSERT_GT(Heard(ear, kInWest, 12.0f), 0.0f);
    Transform3f place = Transform3f::Identity();
    place.Position = kInEast;
    Zones.Volumes.Add(AcousticEdge{ .Decibels = 30.0f },
                      { .Shape = CollisionShape::MakeBox({ 0.5f, 0.5f, 0.5f }), .IsTrigger = true }, place);
    EXPECT_EQ(Heard(ear, kInWest, 12.0f), 0.0f);
}

TEST_F(HearingBehindWallsTest, WhereNothingWasBakedAnAcousticEdgeCountsForNothing)
{
    const EntityId ear = Harness.Ear(kInEast);
    Transform3f place = Transform3f::Identity();
    place.Position = kInEast;
    Zones.Volumes.Add(AcousticEdge{ .Decibels = 30.0f },
                      { .Shape = CollisionShape::MakeBox({ 0.5f, 0.5f, 0.5f }), .IsTrigger = true }, place);
    EXPECT_GT(Heard(ear, kInWest, 12.0f), 0.0f);
    EXPECT_EQ(Harness.CoverageOf(ear), ScanCoverage::Complete);
}

TEST_F(HearingBehindWallsTest, ThroughAWorldLinkASoundIsAsNearAsItLooks)
{
    PutRooms({});
    const EntityId ear = Harness.Ear({ 10.2f, 1.0f, 3.0f });
    const Vec3d sound(1.0f, 1.0f, 3.0f);
    EXPECT_EQ(Heard(ear, sound, 6.0f), 0.0f);
    const ApertureFrame inWest{ .Origin = { 0.0f, 1.05f, 3.0f },
                                .Normal = { 1.0f, 0.0f, 0.0f },
                                .Right = { 0.0f, 0.0f, 1.0f },
                                .Up = Vec3d::Up(),
                                .HalfExtents = { 0.5f, 1.05f } };
    ApertureFrame inEast = ApertureFromBehind(inWest);
    inEast.Origin.X = kRoom * 2.0f + kWall;
    const AcousticLink link{ .ZoneA = kHouse, .ZoneB = kHouse, .FrameA = inWest, .FrameB = inEast };
    Zones.JoinLinks({ &link, 1 });
    EXPECT_NEAR(Heard(ear, sound, 6.0f), 0.5f, 0.01f) << "three metres by the link, nine and a wall without";
}

TEST_F(HearingBehindWallsTest, ASoundForOneObserverAloneIsHeardThroughAnything)
{
    PutRooms({});
    const EntityId struck = Harness.Ear(kInEast);
    ASSERT_TRUE(StagePerceptionStimulus(Harness.Entities, { .Source = Maker, .Position = kInWest, .Only = struck }));
    Harness.Step();
    ASSERT_NE(Harness.Heard(struck, Maker), nullptr);
    EXPECT_FLOAT_EQ(Harness.Heard(struck, Maker)->Confidence, 1.0f);
    EXPECT_EQ(Stats().Walks, 0u);
}

TEST_F(HearingBehindWallsTest, PastTheWalksTheQuietestGoByStraightLineAndTheScanSaysSo)
{
    PutRooms({});
    const EntityId ear = Harness.Ear(kInEast);
    const EntityId elsewhere = Harness.Ear({ 11.0f, 1.6f, 0.5f });
    const EntityId quiet = Harness.Entities.CreateEntity();
    const auto makeOneQuietAndLoud = [&](std::uint32_t loud)
    {
        ASSERT_TRUE(StagePerceptionStimulus(Harness.Entities, { .Source = quiet, .Position = kInWest, .Radius = 7.0f }));
        for (std::uint32_t made = 0; made < loud; ++made)
            Make(kInWest, 12.0f);
        Harness.Step();
    };
    makeOneQuietAndLoud(HearingStats::kMostWalks - 1);
    EXPECT_EQ(Harness.HeardCount(ear), 0u);
    EXPECT_EQ(Stats().Walks, HearingStats::kMostWalks);
    EXPECT_EQ(Stats().Unasked, 0u);
    EXPECT_EQ(Harness.CoverageOf(ear), ScanCoverage::Complete);

    makeOneQuietAndLoud(HearingStats::kMostWalks);
    EXPECT_EQ(Harness.HeardCount(ear), 1u);
    EXPECT_NE(Harness.Heard(ear, quiet), nullptr) << "as if there were no wall";
    EXPECT_EQ(Stats().Unasked, 1u);
    EXPECT_EQ(Stats().PartialScans, 1u);
    EXPECT_EQ(Harness.CoverageOf(ear), ScanCoverage::Partial);
    EXPECT_EQ(Harness.CoverageOf(elsewhere), ScanCoverage::Complete) << "it was out of reach of that one";
}

TEST_F(HearingBehindWallsTest, PastTheQuestionsTheRestGoByStraightLineAndTheirScansSaySo)
{
    PutRooms({});
    std::vector<EntityId> ears;
    for (std::uint32_t placed = 0; placed <= HearingStats::kMostQuestions; ++placed)
        ears.push_back(Harness.Ear(kInEast));
    Make(kInWest, 12.0f);
    Harness.Step();
    EXPECT_EQ(Stats().Questions, HearingStats::kMostQuestions);
    EXPECT_EQ(Stats().Unasked, 1u);
    EXPECT_EQ(Harness.Heard(ears[ears.size() - 2], Maker), nullptr);
    EXPECT_EQ(Harness.CoverageOf(ears[ears.size() - 2]), ScanCoverage::Complete);
    EXPECT_NE(Harness.Heard(ears.back(), Maker), nullptr) << "as if there were no wall";
    EXPECT_EQ(Harness.CoverageOf(ears.back()), ScanCoverage::Partial);
}

TEST_F(HearingBehindWallsTest, SoundsNobodyCouldHearTakeNoneOfTheLimit)
{
    PutRooms({});
    const EntityId ear = Harness.Ear(kInEast);
    for (std::uint32_t made = 0; made < 2 * HearingStats::kMostWalks; ++made)
        Make({ 0.5f, 1.6f, 0.5f }, 2.0f);
    Harness.Step();
    EXPECT_EQ(Stats().Walks, 0u);
    EXPECT_EQ(Stats().Unasked, 0u);
    EXPECT_EQ(Harness.CoverageOf(ear), ScanCoverage::Complete);
}
