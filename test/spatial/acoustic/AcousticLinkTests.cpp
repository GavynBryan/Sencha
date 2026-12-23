#include "../../support/AcousticBaking.h"

#include <physics/components/Collider.h>
#include <spatial/acoustic/AcousticMaterials.h>
#include <spatial/acoustic/AcousticQuery.h>
#include <spatial/acoustic/ZoneAcoustics.h>
#include <zone/WorldPartitionManifest.h>

#include <math/DistanceFalloff.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

using namespace WalledRooms;

namespace
{
constexpr ZoneId kHere{ 11 };
constexpr ZoneId kFarOff{ 12 };
constexpr float kEar = 1.6f;
constexpr Vec3d kAway(500.0f, 0.0f, 0.0f);

ApertureFrame Aperture(const Vec3d& middle, const Vec3d& front)
{
    ApertureFrame frame;
    frame.Origin = middle;
    frame.Normal = front;
    frame.Up = Vec3d::Up();
    frame.Right = frame.Normal.Cross(frame.Up);
    frame.HalfExtents = Vec2d(0.5f, 1.05f);
    return frame;
}

Level OneRoom()
{
    Level level;
    AddShell(level, { kRoom, kHeight, kRoom });
    return level;
}

LoadedAcousticZone Loaded(const Level& level)
{
    return { .Zone = Bake(level).Zone, .SurfaceTags = {}, .Ways = {}, .Joins = {} };
}

float FallingOff(float metres)
{
    return 1.0f / std::max(metres, 1.0f);
}

// As the game's sounds do: hardly any quieter for being a little farther off.
float FallingOffSlowly(float metres)
{
    const float strength = DistanceFalloff{ .Inner = 1.0f, .Outer = 30.0f }.StrengthAt(metres);
    return strength * strength;
}

using GainAt = float (*)(float metres);

AcousticLoss QuietingOf(std::span<const AcousticArrival> arrivals, const Vec3d& here, GainAt gainAt)
{
    const AcousticMix mix = MixArrivals(arrivals, here, gainAt);
    return { -20.0f * std::log10(mix.Gain), -20.0f * std::log10(mix.HighGain) };
}

std::optional<AcousticRoute> ByLink(std::span<const AcousticArrival> arrivals)
{
    const auto found = std::ranges::find_if(arrivals, [](const AcousticArrival& arrival)
                                            { return arrival.Route.PassesLink; });
    return found != arrivals.end() ? std::optional(found->Route) : std::nullopt;
}

// Two rooms half a kilometre apart. The east wall of one is linked to the west wall of the other, so walking into
// it goes straight on in the other.
class AcousticLinkTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        Zones.Put(kHere, Loaded(OneRoom()), {});
        PutFarRoom();
    }

    void PutFarRoom()
    {
        Level level = OneRoom();
        level.Move(kAway);
        Zones.Put(kFarOff, Loaded(level), {});
    }

    std::span<const AcousticArrival> Between(const Vec3d& here, const Vec3d& there)
    {
        Query.StandAt(Zones, here);
        return Query.Ask(there, {});
    }

    AcousticLoss Quieter(const Vec3d& here, const Vec3d& there)
    {
        return QuietingOf(Between(here, there), here, FallingOff);
    }

    float Loudness(const Vec3d& here, const Vec3d& there) { return -Quieter(here, there).Decibels; }

    void AddEdge(const Vec3d& middle, const Vec3d& halfExtents)
    {
        Transform3f place = Transform3f::Identity();
        place.Position = middle;
        Zones.Volumes.Add(AcousticEdge{ .Decibels = 10.0f },
                          { .Shape = CollisionShape::MakeBox(halfExtents), .IsTrigger = true }, place);
    }

    // Each end on a thin screen in the middle of its room, with air behind.
    void HangOnScreens()
    {
        Level level = OneRoom();
        level.AddSolid({ 3.0f, 0.0f, 2.3f }, { 3.2f, kHeight, 3.7f });
        Zones.Put(kHere, Loaded(level), {});
        level.Move(kAway);
        Zones.Put(kFarOff, Loaded(level), {});
        Link.FrameA = Aperture({ 3.0f, 1.05f, 3.0f }, { -1.0f, 0.0f, 0.0f });
        Link.FrameB = Aperture(kAway + Vec3d(3.2f, 1.05f, 3.0f), { 1.0f, 0.0f, 0.0f });
        Zones.JoinLinks({ &Link, 1 });
    }

    static constexpr Vec3d InFrontHere{ 1.5f, kEar, 3.0f };
    static constexpr Vec3d BehindHere{ 3.6f, kEar, 3.1f };
    static constexpr Vec3d InFrontThere = kAway + Vec3d(4.7f, kEar, 3.0f);
    static constexpr Vec3d BehindThere = kAway + Vec3d(2.6f, kEar, 3.0f);

    AcousticZones Zones;
    AcousticQuery Query;
    AcousticLink Link{ .ZoneA = kHere,
                       .ZoneB = kFarOff,
                       .FrameA = Aperture({ kRoom, 1.05f, 3.0f }, { -1.0f, 0.0f, 0.0f }),
                       .FrameB = Aperture(kAway + Vec3d(0.0f, 1.05f, 3.0f), { 1.0f, 0.0f, 0.0f }) };
    Vec3d Listener{ 4.0f, kEar, 3.0f };
    Vec3d Sound = kAway + Vec3d(2.0f, kEar, 3.0f);
};
} // namespace

TEST_F(AcousticLinkTest, StraightThroughItASoundIsAsNearAsItLooksAndWhole)
{
    EXPECT_FALSE(ByLink(Between(Listener, Sound))) << "no link yet";
    EXPECT_EQ(Query.Walked().LeastMetresByLinkTo(Sound), std::numeric_limits<float>::infinity());
    Zones.JoinLinks({ &Link, 1 });
    const std::span<const AcousticArrival> arrivals = Between(Listener, Sound);
    const std::optional<AcousticRoute> route = ByLink(arrivals);
    ASSERT_TRUE(route);
    EXPECT_NEAR(route->Metres, 4.0f, 0.01f);
    EXPECT_NEAR(route->Loss.Decibels, 0.0f, 0.01f);
    EXPECT_NEAR(route->FirstPoint.X, kRoom, 0.01f) << "from the end of the link that is in this room";
    EXPECT_NEAR(route->LastPoint.X, kAway.X, 0.01f);
    EXPECT_NEAR(Query.Walked().LeastMetresByLinkTo(Sound), 4.0f, 0.01f);
    const AcousticMix mix = MixArrivals(arrivals, Listener, FallingOff);
    EXPECT_NEAR(mix.Gain, 0.25f, 0.01f) << "not held to how loud it is half a kilometre off";
    EXPECT_GT(mix.Toward.X, 0.9f);
}

TEST_F(AcousticLinkTest, ItIsHeardAlikeFromEitherEnd)
{
    Zones.JoinLinks({ &Link, 1 });
    const Vec3d aside(1.0f, kEar, 5.0f);
    const Vec3d beyond = kAway + Vec3d(3.0f, 0.5f, 0.5f);
    const std::optional<AcousticRoute> there = ByLink(Between(aside, beyond));
    const std::optional<AcousticRoute> back = ByLink(Between(beyond, aside));
    ASSERT_TRUE(there && back);
    EXPECT_NEAR(there->Metres, back->Metres, 0.2f);
    EXPECT_NEAR(there->Loss.Decibels, back->Loss.Decibels, 0.5f);
    EXPECT_NEAR(Vec3d::Distance(there->LastPoint, back->FirstPoint), 0.0f, 0.3f);
}

TEST_F(AcousticLinkTest, OneThatTurnsTurnsWhatComesThrough)
{
    Link.FrameB = Aperture(kAway + Vec3d(3.0f, 1.05f, 0.0f), { 0.0f, 0.0f, 1.0f });
    Zones.JoinLinks({ &Link, 1 });
    // Straight in at one end is straight out at the other, now along z.
    const std::optional<AcousticRoute> route = ByLink(Between(Listener, kAway + Vec3d(3.0f, kEar, 2.0f)));
    ASSERT_TRUE(route);
    EXPECT_NEAR(route->Metres, 4.0f, 0.01f);
    EXPECT_NEAR(route->Loss.Decibels, 0.0f, 0.01f);
    EXPECT_NEAR(route->LastPoint.Z, 0.0f, 0.01f);
}

TEST_F(AcousticLinkTest, PastOneThatTurnsTheWayGoesStraightOnThroughADoorway)
{
    Level twoRooms = TwoRooms({ &kDoor, 1 });
    twoRooms.Move(kAway);
    Zones.Put(kFarOff, Loaded(twoRooms), {});
    // Into the east wall here, and out of the east wall there, facing back west.
    constexpr float kEastWall = kRoom * 2.0f + kWall;
    Link.FrameB = Aperture(kAway + Vec3d(kEastWall, 1.05f, 3.0f), { -1.0f, 0.0f, 0.0f });
    Zones.JoinLinks({ &Link, 1 });
    // Left of the middle here is left of it there, which is the other way along z.
    constexpr Vec3d kAside(0.0f, 0.0f, 0.3f);
    const std::optional<AcousticRoute> route = ByLink(Between(Listener + kAside, Sound - kAside));
    ASSERT_TRUE(route);
    EXPECT_EQ(route->TurnCount, 2u);
    EXPECT_NEAR(route->Metres, (kRoom - Listener.X) + kEastWall - 2.0f, 0.002f);
    EXPECT_NEAR(route->Loss.Decibels, 0.0f, 0.01f) << "it never turns a corner";
}

TEST_F(AcousticLinkTest, WalkingThroughItNeverJumps)
{
    Zones.JoinLinks({ &Link, 1 });
    const Vec3d aside = kAway + Vec3d(2.0f, kEar, 5.0f);
    float before = Loudness({ 4.0f, kEar, 3.0f }, aside);
    for (float walked = 4.1f; walked < 8.0f; walked += 0.1f)
    {
        const bool isThrough = walked > kRoom;
        const Vec3d here = isThrough ? kAway + Vec3d(walked - kRoom, kEar, 3.0f) : Vec3d(walked, kEar, 3.0f);
        const float now = Loudness(here, aside);
        EXPECT_NEAR(now, before, 1.0f) << walked << " m along";
        before = now;
    }
}

TEST_F(AcousticLinkTest, FromBehindOneItIsHeardOnlyRoundItsEdge)
{
    HangOnScreens();
    const std::optional<AcousticRoute> before = ByLink(Between(InFrontHere, InFrontThere));
    ASSERT_TRUE(before);
    EXPECT_NEAR(before->Loss.Decibels, 0.0f, 0.01f);

    const std::optional<AcousticRoute> behind = ByLink(Between(BehindHere, InFrontThere));
    ASSERT_TRUE(behind);
    EXPECT_GT(behind->Loss.Decibels, 8.0f);
    EXPECT_GT(behind->Loss.HighDecibels, 18.0f);
    EXPECT_NEAR(std::abs(behind->FirstPoint.Z - Link.FrameA.Origin.Z), Link.FrameA.HalfExtents.X, 0.01f);

    const std::optional<AcousticRoute> back = ByLink(Between(InFrontThere, BehindHere));
    ASSERT_TRUE(back);
    EXPECT_NEAR(back->Loss.Decibels, behind->Loss.Decibels, 0.1f) << "alike from either end";
    EXPECT_NEAR(back->Metres, behind->Metres, 0.01f);

    const std::optional<AcousticRoute> bothBehind = ByLink(Between(BehindHere, BehindThere));
    ASSERT_TRUE(bothBehind);
    EXPECT_GT(bothBehind->Loss.Decibels, behind->Loss.Decibels + 5.0f) << "it turns back at both ends";
}

TEST_F(AcousticLinkTest, WalkingRoundBehindOneNeverJumps)
{
    HangOnScreens();
    const Vec3d middle = Link.FrameA.Origin;
    std::vector<Vec3d> round;
    for (float angle = 0.0f; angle < std::numbers::pi_v<float> * 2.0f; angle += 0.02f)
        round.push_back({ middle.X - 1.6f * std::cos(angle), kEar, middle.Z + 1.6f * std::sin(angle) });
    std::vector<Vec3d> across;
    for (float along = -2.0f; along < 2.0f; along += 0.03f)
        across.push_back({ middle.X + 0.6f, kEar, middle.Z + along });
    // In small steps, as right at an edge it rises steeply without a jump.
    std::vector<Vec3d> acrossNearTheFloor;
    for (float along = -0.6f; along < 0.6f; along += 0.005f)
        acrossNearTheFloor.push_back({ middle.X + 0.3f, 0.05f, middle.Z + along });
    std::vector<Vec3d> acrossClose;
    for (float along = -1.0f; along < 1.0f; along += 0.005f)
        acrossClose.push_back({ middle.X + 0.23f, middle.Y, middle.Z + along });
    std::vector<Vec3d> pastASide;
    for (float along = -0.5f; along < 0.5f; along += 0.005f)
        pastASide.push_back({ middle.X + along, kEar, middle.Z + 0.6f });
    const Vec3d besideThere = Link.FrameB.Origin + Vec3d(0.21f, 0.0f, 1.57f);
    for (const Vec3d& sound : { besideThere, InFrontThere, InFrontThere - Vec3d(0.0f, 1.4f, 0.0f),
                                InFrontThere + Vec3d(0.0f, 1.2f, 0.0f), BehindThere, BehindThere + Vec3d(-0.8f, 0.0f, 1.0f),
                                BehindThere + Vec3d(0.4f, 0.0f, -1.5f), BehindThere - Vec3d(0.0f, 1.4f, 0.0f) })
    {
        // It is as loud both ways, and from here there is one walk to make.
        Query.StandAt(Zones, sound);
        for (const std::vector<Vec3d>& walk : { round, across, acrossNearTheFloor, acrossClose, pastASide })
            for (const GainAt gainAt : { FallingOff, FallingOffSlowly })
            {
                AcousticLoss before = QuietingOf(Query.Ask(walk.front(), {}), sound, gainAt);
                for (const Vec3d& here : walk)
                {
                    const AcousticLoss now = QuietingOf(Query.Ask(here, {}), sound, gainAt);
                    const auto where = ::testing::Message() << "at " << here.X << ", " << here.Y << ", " << here.Z
                                                            << ", sound at " << sound.X - kAway.X << ", " << sound.Y << ", "
                                                            << sound.Z;
                    EXPECT_NEAR(now.Decibels, before.Decibels, 0.7f) << where;
                    EXPECT_NEAR(now.HighDecibels, before.HighDecibels, 1.5f) << where;
                    before = now;
                }
            }
    }
}

TEST_F(AcousticLinkTest, AHairPastOneIsStillStandingInIt)
{
    HangOnScreens();
    const float at = Loudness({ Link.FrameA.Origin.X - 0.01f, kEar, 3.0f }, InFrontThere);
    EXPECT_NEAR(Loudness({ Link.FrameA.Origin.X + 0.05f, kEar, 3.0f }, InFrontThere), at, 0.5f);
}

TEST_F(AcousticLinkTest, BesideOneAFarSoundInPlainViewIsHeardFromIt)
{
    Level hall;
    AddShell(hall, { 80.0f, kHeight, kRoom });
    Zones.Put(kHere, Loaded(hall), {});
    Link = { .ZoneA = kHere,
             .ZoneB = kHere,
             .FrameA = Aperture({ 0.0f, 1.05f, 3.0f }, { 1.0f, 0.0f, 0.0f }),
             .FrameB = Aperture({ 80.0f, 1.05f, 3.0f }, { -1.0f, 0.0f, 0.0f }) };
    Zones.JoinLinks({ &Link, 1 });
    const Vec3d here(2.0f, kEar, 3.0f);
    const std::span<const AcousticArrival> arrivals = Between(here, { 77.0f, kEar, 3.0f });
    ASSERT_EQ(arrivals.size(), 2u) << "along the hall and by the link";
    EXPECT_EQ(arrivals.front().Kind, AcousticArrivalKind::Direct);
    const std::optional<AcousticRoute> route = ByLink(arrivals);
    ASSERT_TRUE(route);
    EXPECT_NEAR(route->Metres, 5.0f, 0.01f);
    EXPECT_LT(MixArrivals(arrivals, here, FallingOff).Toward.X, -0.5f) << "from behind, where the link is";
}

TEST_F(AcousticLinkTest, OneLinkLeadsToTheNext)
{
    constexpr ZoneId kFarther{ 13 };
    Level level = OneRoom();
    level.Move(kAway * 2.0f);
    Zones.Put(kFarther, Loaded(level), {});
    const AcousticLink next{ .ZoneA = kFarOff,
                             .ZoneB = kFarther,
                             .FrameA = Aperture(kAway + Vec3d(kRoom, 1.05f, 3.0f), { -1.0f, 0.0f, 0.0f }),
                             .FrameB = Aperture(kAway * 2.0f + Vec3d(0.0f, 1.05f, 3.0f), { 1.0f, 0.0f, 0.0f }) };
    Zones.JoinLinks(std::array{ Link, next });
    const Vec3d beyondBoth = kAway * 2.0f + Vec3d(1.0f, kEar, 3.0f);
    const std::optional<AcousticRoute> route = ByLink(Between(Listener, beyondBoth));
    ASSERT_TRUE(route);
    EXPECT_NEAR(route->Metres, 2.0f + kRoom + 1.0f, 0.01f);
    EXPECT_NEAR(route->Loss.Decibels, 0.0f, 0.01f);
    EXPECT_NEAR(Query.Walked().LeastMetresByLinkTo(beyondBoth), route->Metres, 0.01f);
}

TEST_F(AcousticLinkTest, OneSunkInAWallLetsNothingThrough)
{
    Link.FrameA.Origin.X += 0.15f;
    Zones.JoinLinks({ &Link, 1 });
    EXPECT_FALSE(ByLink(Between(Listener, Sound)));
}

TEST_F(AcousticLinkTest, ItGoesWithEitherZoneAndComesBackWhenJoinedAgain)
{
    Zones.JoinLinks({ &Link, 1 });
    Query.StandAt(Zones, Listener);
    Zones.Remove(kFarOff);
    EXPECT_FALSE(ByLink(Query.Ask(Sound, {})));
    PutFarRoom();
    EXPECT_FALSE(ByLink(Query.Ask(Sound, {})));
    Zones.JoinLinks({ &Link, 1 });
    EXPECT_TRUE(ByLink(Query.Ask(Sound, {})));
    Zones.JoinLinks({});
    EXPECT_FALSE(ByLink(Query.Ask(Sound, {})));
    EXPECT_FALSE(Query.Walked().PassesLinks());
}

TEST_F(AcousticLinkTest, OneMoreLeavesThoseThereAreAsTheyWere)
{
    AcousticLink another = Link;
    another.FrameA = Aperture({ 3.0f, 1.05f, 0.0f }, { 0.0f, 0.0f, 1.0f });
    using Openings = std::multiset<std::uint32_t>;
    const auto openings = [&] {
        Openings all;
        for (const ZoneId zone : { kHere, kFarOff })
            for (const AcousticWay& way : Zones.Find(zone)->Joins)
                all.insert(way.Opening);
        return all;
    };
    Zones.JoinLinks({ &Link, 1 });
    const Openings ofLink = openings();
    const std::uint64_t version = Zones.Version();
    Zones.JoinLinks(std::array{ another, Link });
    EXPECT_NE(Zones.Version(), version);
    Openings ofAnother = openings();
    for (const std::uint32_t opening : ofLink)
        ASSERT_FALSE(ofAnother.extract(opening).empty()) << "looked for again";
    EXPECT_FALSE(ofAnother.empty());
    Zones.JoinLinks({ &another, 1 });
    EXPECT_EQ(openings(), ofAnother);
}

TEST_F(AcousticLinkTest, JoiningLinksAgainLeavesTheDocksOpen)
{
    // The same room as another zone has it, docked across its middle.
    DockEndpoint dock;
    dock.OtherZone = kHere;
    dock.Frame = Aperture({ kRoom * 0.5f, 1.05f, 3.0f }, { 1.0f, 0.0f, 0.0f });
    Zones.Put(ZoneId{ 13 }, Loaded(OneRoom()), { &dock, 1 });
    const auto docked = [&] {
        return std::ranges::count_if(Zones.Find(kHere)->Joins, [](const AcousticWay& way) { return !way.Mapping; });
    };
    const auto before = docked();
    ASSERT_GT(before, 0);
    Zones.JoinLinks({ &Link, 1 });
    Zones.JoinLinks({});
    EXPECT_EQ(docked(), before);
}

TEST_F(AcousticLinkTest, RoundAPillarASoundComesOnceThoughAnotherZoneHasItToo)
{
    // Another zone has the east half of the room as well.
    Level room = OneRoom();
    room.AddSolid({ 3.8f, 0.0f, 2.8f }, { 4.2f, kHeight, 3.2f });
    Zones.Put(kHere, Loaded(room), {});
    const Aabb3d all = room.Bounds();
    const float middle = kRoom * 0.5f;
    DockEndpoint dock;
    dock.OtherZone = kHere;
    dock.Frame = Aperture({ middle, 1.05f, 3.0f }, { -1.0f, 0.0f, 0.0f });
    LoadedAcousticZone eastHalf{ .Zone = Bake(room, Aabb3d({ middle, all.Min.Y, all.Min.Z }, all.Max)).Zone,
                                 .SurfaceTags = {}, .Ways = {}, .Joins = {} };
    Zones.Put(ZoneId{ 13 }, std::move(eastHalf), { &dock, 1 });
    Zones.JoinLinks({ &Link, 1 });
    const std::span<const AcousticArrival> arrivals = Between({ 1.0f, kEar, 3.0f }, { 5.0f, kEar, 3.0f });
    ASSERT_EQ(arrivals.size(), 2u);
    EXPECT_EQ(arrivals[0].Kind, AcousticArrivalKind::Through);
    EXPECT_EQ(arrivals[1].Kind, AcousticArrivalKind::Around);
}

TEST_F(AcousticLinkTest, AnEdgeIsCrossedOnlyWhereTheWayCrossesIt)
{
    Zones.JoinLinks({ &Link, 1 });
    // Each drawn round one of the rooms, and 2 cm short of the wall that has the link.
    AddEdge({ 2.99f, 1.5f, 3.0f }, { 2.99f, 1.5f, 3.0f });
    AddEdge(kAway + Vec3d(3.01f, 1.5f, 3.0f), { 2.99f, 1.5f, 3.0f });
    EXPECT_NEAR(ByLink(Between(Listener, Sound))->Loss.Decibels, 0.0f, 0.01f) << "the link opens inside both";
    AddEdge(Sound, { 0.5f, 0.5f, 0.5f });
    EXPECT_NEAR(ByLink(Between(Listener, Sound))->Loss.Decibels, 10.0f, 0.01f);
    AddEdge(Listener, { 0.5f, 0.5f, 0.5f });
    EXPECT_NEAR(ByLink(Between(Listener, Sound))->Loss.Decibels, 20.0f, 0.01f);
}
