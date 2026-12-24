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
    const auto a = [](float pitch, float roll = 0.0f) { return Aperture(kEntryAt, pitch, 0.0f, roll); };
    const auto b = [](float pitch, float roll = 0.0f) { return Aperture(kExitAt, pitch, 0.0f, roll); };
    const Vec3d west(-1.0f, 0.0f, 0.0f);
    return {
        { "wall to wall", a(0), b(0), kUp, kUp },
        { "wall to floor", a(0), b(90), kSouth, kSouth },
        { "floor to floor", a(90), b(90), -kUp, -kUp },
        { "wall to ceiling", a(0), b(-90), kNorth, kUp },
        { "floor to ceiling", a(90), b(-90), kUp, kUp },
        { "ceiling to ceiling", a(-90), b(-90), kNorth, kNorth },
        { "slope to wall", a(40), b(0), Leaning(40, kSouth), Leaning(40, kSouth) },
        { "wall to wall on its side", a(0), b(0, 90), west, west },
        { "wall to wall upside down", a(0), b(0, 180), -kUp, -kUp },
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

LinkArrival ArrivalOf(const WorldLink& link, const LinkEndFrames& ends, DockSide entered)
{
    const std::optional<LinkArrival> arrival = ArrivalThrough(link, ends, entered, CharacterController{});
    EXPECT_TRUE(arrival.has_value());
    return arrival.value_or(LinkArrival{});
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
        ExpectNear(ArrivalOf(carrying, ends, DockSide::A).Up, joined.CarriedOutOfB, name + ", out of B");
        ExpectNear(ArrivalOf(carrying, ends, DockSide::B).Up, joined.CarriedOutOfA, name + ", out of A");
        for (const DockSide entered : { DockSide::A, DockSide::B })
            EXPECT_EQ(ArrivalOf(LinkOf(LinkGravity::Preserved), ends, entered).Up, kUp) << joined.Name;
    }
}

// The figure is only as good as this: a character with the stance the preview takes for granted goes through the
// engine's own crossing.
TEST(LinkArrival, IsWhatACharacterHasAfterReallyGoingThrough)
{
    for (const Joined& joined : EveryPair())
        for (const LinkGravity gravity : { LinkGravity::Preserved, LinkGravity::Carried })
            for (const bool intoA : { true, false })
            {
                Passage passage{ joined.Name, intoA ? joined.A : joined.B, intoA ? joined.B : joined.A, 6.0f };
                passage.Gravity = gravity;
                SCOPED_TRACE(std::string(joined.Name) + (intoA ? ", into A" : ", into B")
                             + (gravity == LinkGravity::Carried ? ", carried" : ", preserved"));
                const ApertureFrame entry = MakeApertureFrame(passage.Entry, passage.Half);
                const ApertureFrame exit = MakeApertureFrame(passage.Exit, passage.Half);
                const bool alongAWall = gravity == LinkGravity::Carried && entry.Normal.Y < -0.9f
                    && !ApertureMappingKeepsWorldUp(entry, exit);
                const GravityFrame stands{ alongAWall ? ShortestTurnFromUp(entry.Up) : Quatf::Identity() };
                Vec3d heading = -entry.Normal;
                if (entry.Normal.Y > 0.9f)
                    heading = entry.Up;
                else if (entry.Normal.Y < -0.9f && !alongAWall)
                    heading = -entry.Up;

                Traveller traveller(passage, { YawOfDirection(WorldToFrame(stands, heading)), 0.0f }, 0.5f,
                                    stands.Rotation);
                traveller.TickUntilCrossed();

                const LinkArrival arrival =
                    ArrivalOf(LinkOf(gravity), { traveller.Door().FrameA, traveller.Door().FrameB }, DockSide::A);
                ExpectNear(arrival.Up, UpOf(traveller.Frame()), "up");
                ExpectNear(arrival.Pose.Forward(),
                           StandingRotation(traveller.Frame(), traveller.Look().Yaw).RotateVector(Vec3d::Forward()),
                           "facing");
            }
}

TEST(LinkArrival, FacesAwayFromAWallItComesOutOf)
{
    for (const float entryPitch : { 0.0f, 90.0f, -90.0f, 40.0f })
    {
        const LinkEndFrames ends = FramesOf(Aperture(kEntryAt, entryPitch, 0), Aperture(kExitAt, 0, 70));
        const LinkArrival arrival = ArrivalOf(LinkOf(LinkGravity::Preserved), ends, DockSide::A);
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
            const LinkArrival arrival = ArrivalOf(LinkOf(gravity), ends, DockSide::A);
            const Vec3d toHead = arrival.Up * CapsuleHalfSegment(person);
            const Vec3d& centre = arrival.Pose.Position;
            EXPECT_NEAR(CapsuleSupportInterval(ends.B, centre - toHead, centre + toHead, person.Radius).Near,
                        ApertureTolerance::ClearHysteresis, kNear)
                << joined.Name;
            ExpectNear(arrival.Pose.Up(), arrival.Up, joined.Name);
            if (std::abs(arrival.Up.Dot(ends.B.Normal)) > kNear)
                continue;
            float lowest = 0.0f;
            for (const Vec2d corner : { half, Vec2d{ -half.X, half.Y }, Vec2d{ half.X, -half.Y }, half * -1.0f })
                lowest = std::min(lowest, (AperturePoint(ends.B, corner) - centre).Dot(arrival.Up));
            EXPECT_NEAR(lowest, -CapsuleHalfHeight(person), kNear) << joined.Name << ": the feet are on the edge";
        }
}

TEST(LinkArrival, NobodyComesOutWhereALinkLetsNobodyIn)
{
    const LinkEndFrames ends = FramesOf(Aperture(kEntryAt, 0, 0), Aperture(kExitAt, 0, 90));
    const auto arrives = [&](std::uint32_t directions, DockSide entered) {
        const WorldLink link = LinkOf(LinkGravity::Carried, directions);
        return ArrivalThrough(link, ends, entered, CharacterController{}).has_value();
    };
    EXPECT_TRUE(arrives(DockDirectionBoth, DockSide::A));
    EXPECT_TRUE(arrives(DockDirectionBoth, DockSide::B));
    EXPECT_TRUE(arrives(DockDirectionAToB, DockSide::A));
    EXPECT_FALSE(arrives(DockDirectionAToB, DockSide::B));
    EXPECT_FALSE(arrives(DockDirectionBToA, DockSide::A));
    EXPECT_TRUE(arrives(DockDirectionBToA, DockSide::B));
}
