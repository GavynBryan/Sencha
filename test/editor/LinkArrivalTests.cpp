// Where Kyusu says somebody comes out of a link and how they stand, against what a character has after really going
// through (docs/zone/links.md, "Who arrives, and how they stand").

#include "TiltedLinkTraveller.h"

#include "document/LinkArrival.h"

#include <math/geometry/3d/ShortestTurnFromUp.h>
#include <physics/components/CharacterController.h>
#include <zone/WorldConnectionComponents.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

using namespace tilted_link_traveller;

namespace
{
constexpr float kNear = 1.0e-3f;
const Vec3d kUp = Vec3d::Up();
// The top of an opening in a floor pitched up from facing north, and of one in a ceiling pitched down.
const Vec3d kSouth(0.0f, 0.0f, 1.0f);
const Vec3d kNorth(0.0f, 0.0f, -1.0f);

struct Joined
{
    const char* Name;
    Transform3f A;
    Transform3f B;
    // How somebody stands after going in at A, and after going in at B, where gravity is carried.
    Vec3d CarriedOutOfB;
    Vec3d CarriedOutOfA;
};

Vec3d Leaning(float degrees, const Vec3d& towards)
{
    return kUp * std::cos(ToRadians(degrees)) + towards * std::sin(ToRadians(degrees));
}

std::vector<Joined> EveryPair()
{
    const auto a = [](float pitch, float yaw = 0.0f, float roll = 0.0f) {
        return Aperture(kEntryAt, pitch, yaw, roll);
    };
    const auto b = [](float pitch, float yaw = 0.0f, float roll = 0.0f) {
        return Aperture(kExitAt, pitch, yaw, roll);
    };
    const Vec3d west(-1.0f, 0.0f, 0.0f);
    const Vec3d east(1.0f, 0.0f, 0.0f);
    return {
        { "wall to wall", a(0), b(0), kUp, kUp },
        { "wall to floor", a(0), b(90), kSouth, kSouth },
        { "wall to turned floor", a(0), b(90, 90), east, kSouth },
        { "wall to rolled floor", a(0), b(90, 0, 90), west, kSouth },
        { "wall to floor a degree off", a(0), b(89), Leaning(89, kSouth), Leaning(89, kSouth) },
        { "floor to floor", a(90), b(90), -kUp, -kUp },
        { "wall to ceiling", a(0), b(-90), kNorth, kUp },
        { "wall to turned ceiling", a(0), b(-90, 90), west, kUp },
        { "wall to rolled ceiling", a(0), b(-90, 0, 90), west, kUp },
        { "wall to ceiling a degree off", a(0), b(-89), Leaning(89, kNorth), kUp },
        { "floor to ceiling", a(90), b(-90), kUp, kUp },
        { "floor to turned ceiling", a(90), b(-90, 90), kUp, kUp },
        { "floor to rolled ceiling", a(90), b(-90, 0, 90), kUp, kUp },
        { "floor to ceiling a degree off", a(90), b(-89), Leaning(1, kSouth), Leaning(1, kSouth) },
        { "floor a degree off to ceiling", a(89), b(-90), Leaning(1, kNorth), Leaning(1, kNorth) },
        { "ceiling to ceiling", a(-90), b(-90), kNorth, kNorth },
        { "slope to wall", a(40), b(0), Leaning(40, kSouth), Leaning(40, kSouth) },
        { "slope of 50 to wall", a(50), b(0), Leaning(50, kSouth), Leaning(50, kSouth) },
        { "slope of 60 to wall", a(60), b(0), Leaning(60, kSouth), Leaning(60, kSouth) },
        { "wall to overhang", a(0), b(-50), Leaning(50, kNorth), kUp },
        { "wall to wall on its side", a(0), b(0, 0, 90), west, west },
        { "wall to wall upside down", a(0), b(0, 0, 180), -kUp, -kUp },
    };
}

WorldLink LinkOf(LinkGravity gravity, std::uint32_t directions = DockDirectionBoth)
{
    WorldLink link;
    link.Gravity = gravity;
    link.Directions = directions;
    return link;
}

LinkEndFrames FramesOf(const Transform3f& a, const Transform3f& b, Vec2d half = Passage{}.Half)
{
    return { MakeApertureFrame(a, half), MakeApertureFrame(b, half) };
}

ExpectedArrival ArrivalAt(const WorldLink& link, const LinkEndFrames& ends, DockSide end)
{
    const std::optional<ExpectedArrival> arrival = ExpectedArrivalAt(link, ends, end, CharacterController{});
    EXPECT_TRUE(arrival.has_value());
    return arrival.value_or(ExpectedArrival{});
}

void ExpectNear(const Vec3d& actual, const Vec3d& expected, const std::string& what)
{
    EXPECT_NEAR((actual - expected).Magnitude(), 0.0f, kNear)
        << what << ": " << actual.X << ", " << actual.Y << ", " << actual.Z;
}
}

TEST(LinkArrival, StandsAsTheLinkLeavesThemEachWayThroughEveryPair)
{
    for (const Joined& joined : EveryPair())
    {
        const LinkEndFrames ends = FramesOf(joined.A, joined.B);
        const WorldLink carrying = LinkOf(LinkGravity::Carried);
        const std::string name = joined.Name;
        ExpectNear(ArrivalAt(carrying, ends, DockSide::B).Pose.Up(), joined.CarriedOutOfB, name + ", out of B");
        ExpectNear(ArrivalAt(carrying, ends, DockSide::A).Pose.Up(), joined.CarriedOutOfA, name + ", out of A");
        for (const DockSide end : { DockSide::A, DockSide::B })
        {
            const ExpectedArrival keptUp = ArrivalAt(LinkOf(LinkGravity::Preserved), ends, end);
            ExpectNear(keptUp.Pose.Up(), kUp, name + ", preserved");
            EXPECT_EQ(keptUp.Ground, StandsOn::Floor) << name;
        }
    }
}

namespace
{
// The aim and the gravity the preview takes for granted in whoever goes in.
struct GoingIn
{
    GravityFrame Stands;
    float Yaw;
};

GoingIn AssumedOf(const ApertureFrame& entry, const ApertureFrame& exit, LinkGravity gravity)
{
    const bool intoAFloor = entry.Normal.Y >= ApertureTolerance::FacesUp;
    const bool intoACeiling = entry.Normal.Y <= -ApertureTolerance::FacesUp;
    const GravityFrame fromTheWorldsDown = CarriedGravityFrame({}, ApertureMapping(entry, exit).Rotation);
    const bool endsTooSteep = gravity == LinkGravity::Carried && UpOf(fromTheWorldsDown).Y < ApertureTolerance::FacesUp;
    if (intoACeiling && endsTooSteep)
    {
        const GravityFrame alongTheOpening{ ShortestTurnFromUp(entry.Up) };
        return { alongTheOpening, YawOfDirection(WorldToFrame(alongTheOpening, -entry.Normal)) };
    }
    const Vec3d intoAWall = -entry.Normal;
    const Vec3d heading = intoAFloor ? entry.Up : intoACeiling ? -entry.Up : intoAWall;
    return { GravityFrame{}, YawOfDirection(heading) };
}

void ExpectTheFigureStandsAsACharacterDoes(const Passage& passage)
{
    const GoingIn before = AssumedOf(MakeApertureFrame(passage.Entry, passage.Half),
                                     MakeApertureFrame(passage.Exit, passage.Half), passage.Gravity);
    Traveller traveller(passage, { before.Yaw, 0.0f }, 0.5f, before.Stands.Rotation);
    traveller.TickUntilCrossed();

    const LinkEndFrames ends{ traveller.Door().FrameA, traveller.Door().FrameB };
    const ExpectedArrival arrival = ArrivalAt(LinkOf(passage.Gravity), ends, OtherSide(passage.Entered));
    ExpectNear(arrival.Pose.Up(), UpOf(traveller.Frame()), "up");
    ExpectNear(arrival.Pose.Forward(),
               StandingRotation(traveller.Frame(), traveller.Look().Yaw).RotateVector(Vec3d::Forward()), "facing");
}
}

// The figure is only as good as this: a character with the stance the preview takes for granted goes through the
// engine's own crossing.
TEST(LinkArrival, IsWhatACharacterHasAfterReallyGoingThrough)
{
    for (const Joined& joined : EveryPair())
        for (const LinkGravity gravity : { LinkGravity::Preserved, LinkGravity::Carried })
            for (const bool swapped : { false, true })
                for (const DockSide entered : { DockSide::A, DockSide::B })
                {
                    SCOPED_TRACE(std::string(joined.Name) + (swapped ? ", ends swapped" : "")
                                 + (entered == DockSide::A ? ", into A" : ", into B")
                                 + (gravity == LinkGravity::Carried ? ", carried" : ", preserved"));
                    const bool fromTheFirst = swapped == (entered == DockSide::B);
                    Passage passage{ joined.Name, fromTheFirst ? joined.A : joined.B,
                                     fromTheFirst ? joined.B : joined.A, 6.0f };
                    passage.Gravity = gravity;
                    passage.Entered = entered;
                    ExpectTheFigureStandsAsACharacterDoes(passage);
                }
}

TEST(LinkArrival, StandsOnTheFloorThroughAFloorAndACeilingHungADegreeOff)
{
    for (const float off : { -1.0f, 1.0f })
    {
        const LinkEndFrames ends = FramesOf(Aperture(kEntryAt, 90, 0), Aperture(kExitAt, -90 + off, 0));
        for (const DockSide end : { DockSide::A, DockSide::B })
        {
            const ExpectedArrival arrival = ArrivalAt(LinkOf(LinkGravity::Carried), ends, end);
            const char* outOf = end == DockSide::A ? ", out of the floor" : ", out of the ceiling";
            EXPECT_GT(arrival.Pose.Up().Dot(kUp), std::cos(ToRadians(1.01f))) << off << outOf;
            EXPECT_EQ(arrival.Ground, StandsOn::Floor) << off << outOf;
        }
    }
}

TEST(LinkArrival, TurnsNoMoreThanAnOpeningThatIsHungALittleOff)
{
    constexpr float kWall = 0.0f, kFloor = 90.0f, kCeiling = -90.0f;
    constexpr float kRounding = 0.02f;
    for (const float a : { kWall, kFloor, kCeiling })
        for (const float b : { kWall, kFloor, kCeiling })
            for (const DockSide end : { DockSide::A, DockSide::B })
            {
                const auto facingWithBTurned = [&](float pitchOff, float rollOff) {
                    const LinkEndFrames ends =
                        FramesOf(Aperture(kEntryAt, a, 0), Aperture(kExitAt, b + pitchOff, 0, rollOff));
                    return ArrivalAt(LinkOf(LinkGravity::Carried), ends, end).Pose.Rotation;
                };
                const Quatf asHungTrue = facingWithBTurned(0.0f, 0.0f);
                for (int step = 1; step <= 100; ++step)
                {
                    const float off = 0.05f * static_cast<float>(step);
                    for (const Vec2d turned : { Vec2d{ off, 0 }, Vec2d{ -off, 0 }, Vec2d{ 0, off }, Vec2d{ 0, -off } })
                        ASSERT_LE(ToDegrees(AngleBetween(asHungTrue, facingWithBTurned(turned.X, turned.Y))),
                                  off + kRounding)
                            << a << " to " << b << ", pitched " << turned.X << " and rolled " << turned.Y << " off"
                            << (end == DockSide::A ? ", out of A" : ", out of B");
                }
            }
}

TEST(LinkArrival, FacesAwayFromAWallItComesOutOf)
{
    for (const float entryPitch : { 0.0f, 90.0f, -90.0f, 40.0f })
    {
        const LinkEndFrames ends = FramesOf(Aperture(kEntryAt, entryPitch, 0), Aperture(kExitAt, 0, 70));
        const ExpectedArrival arrival = ArrivalAt(LinkOf(LinkGravity::Preserved), ends, DockSide::B);
        ExpectNear(arrival.Pose.Forward(), ends.B.Normal, "from an entry pitched " + std::to_string(entryPitch));
    }
}

TEST(LinkArrival, StandsWhollyInFrontOfTheOpeningAndOnItsLowestEdge)
{
    const CharacterController person;
    const Vec2d half{ 1.2f, 1.5f };
    for (const Joined& joined : EveryPair())
        for (const LinkGravity gravity : { LinkGravity::Preserved, LinkGravity::Carried })
        {
            const LinkEndFrames ends = FramesOf(joined.A, joined.B, half);
            const ExpectedArrival arrival = ArrivalAt(LinkOf(gravity), ends, DockSide::B);
            const Vec3d up = arrival.Pose.Up();
            const Vec3d toHead = up * CapsuleHalfSegment(person);
            const Vec3d& centre = arrival.Pose.Position;
            EXPECT_NEAR(CapsuleSupportInterval(ends.B, centre - toHead, centre + toHead, person.Radius).Near,
                        ApertureTolerance::ClearHysteresis, kNear)
                << joined.Name;
            if (std::abs(up.Dot(ends.B.Normal)) > kNear)
                continue;
            float lowest = 0.0f;
            for (const Vec2d corner : { half, Vec2d{ -half.X, half.Y }, Vec2d{ half.X, -half.Y }, half * -1.0f })
                lowest = std::min(lowest, (AperturePoint(ends.B, corner) - centre).Dot(up));
            EXPECT_NEAR(lowest, -CapsuleHalfHeight(person), kNear) << joined.Name << ": the feet are on the edge";
        }
}

TEST(LinkArrival, NobodyComesOutWhereALinkLetsNobodyIn)
{
    const LinkEndFrames ends = FramesOf(Aperture(kEntryAt, 0, 0), Aperture(kExitAt, 0, 90));
    const auto arrives = [&](std::uint32_t directions, DockSide end) {
        const WorldLink link = LinkOf(LinkGravity::Carried, directions);
        return ExpectedArrivalAt(link, ends, end, CharacterController{}).has_value();
    };
    EXPECT_TRUE(arrives(DockDirectionBoth, DockSide::A));
    EXPECT_TRUE(arrives(DockDirectionBoth, DockSide::B));
    EXPECT_FALSE(arrives(DockDirectionAToB, DockSide::A));
    EXPECT_TRUE(arrives(DockDirectionAToB, DockSide::B));
    EXPECT_TRUE(arrives(DockDirectionBToA, DockSide::A));
    EXPECT_FALSE(arrives(DockDirectionBToA, DockSide::B));
}
