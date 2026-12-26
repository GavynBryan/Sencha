// What characters and queries meet of a body that is partly through a link (docs/physics/rigid-bodies.md,
// "Images through a link").

#include "LinkedBoxes.h"

#include <physics/BodyInOpening.h>
#include <physics/CharacterMover.h>
#include <physics/PhysicsQueries.h>
#include <world/SimulationAuthority.h>
#include <world/SimulationTimeline.h>
#include <zone/CrossesZones.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace
{
using namespace LinkCrossingTest;
using far_places::Facing;

const CharacterController kBody{};
constexpr float kImmovable = 1.0e6f;
constexpr float kStand = 0.9f; // from what a character stands on to its middle
const GameplayTagId kStone{ 7 };
constexpr float kSlippery = 0.02f;
constexpr In kBothSides[] = { In::Room, In::Hall };

In Opposite(In side)
{
    return side == In::Room ? In::Hall : In::Room;
}

// A floor in the hall, and in the room a wall or a ceiling or a floor, the hall's turned about up as well.
Facing OutOfAFloor(float degrees)
{
    return { "out of a floor", far_places::TurnedDegrees(0.0f, 90.0f - degrees),
             far_places::TurnedDegrees(degrees, 90.0f) };
}

std::vector<Facing> WallsEveryWay()
{
    std::vector<Facing> facings;
    for (const float degrees : kTurns)
    {
        facings.push_back(WallsTurned(degrees));
        facings.push_back(WallTipped(degrees));
    }
    return facings;
}

// Half a turn where either is no way at all.
float DegreesBetween(const Vec3d& a, const Vec3d& b)
{
    if (a.SqrMagnitude() == 0.0f || b.SqrMagnitude() == 0.0f)
        return 180.0f;
    return ToDegrees(std::acos(std::clamp(a.Normalized().Dot(b.Normalized()), -1.0f, 1.0f)));
}

struct Walkers : LinkedBoxes
{
    using LinkedBoxes::LinkedBoxes;

    // Its centre at `local`, in the axes of that side's door.
    EntityId Walker(In side, const Vec3d& local)
    {
        const EntityId character =
            Character(Inside(side, local), PartitionOf(side == In::Room ? kRoom : kHall));
        Movers.Reconcile(Runtime.Entities(), Partitions);
        return character;
    }

    // One the link lets through.
    EntityId Traveller(In side, const Vec3d& local)
    {
        const EntityId character = Walker(side, local);
        Runtime.Entities().AddComponent<CrossesZones>(character);
        return character;
    }

    // In a door's own axes.
    Vec3d Local(In side, const Vec3d& point) const
    {
        return Turned(side).Conjugate().RotateVector(point - Inside(side, Vec3d::Zero()));
    }
    Vec3d Local(In side, EntityId entity) { return Local(side, Centre(entity)); }

    // The bodies step, then the character moves at `velocity`, as they do in a tick of the engine.
    void StepWith(EntityId character, const Vec3d& velocity)
    {
        Step();
        Tick(character, velocity);
    }

    void StepBoth(EntityId a, const Vec3d& velocityOfA, EntityId b, const Vec3d& velocityOfB)
    {
        Step();
        Tick(std::vector{ a, b }, [&](EntityId character) { return character == a ? velocityOfA : velocityOfB; });
    }

    // Straight into that side's door.
    Vec3d Into(In side, float speed) const { return Turned(side).RotateVector(Vec3d(0.0f, 0.0f, speed)); }

    const SupportState& Support(EntityId character)
    {
        return *std::as_const(Runtime.Entities()).TryGet<SupportState>(character);
    }

    // The floor both doors open on to.
    void AddFloors()
    {
        for (const In side : kBothSides)
            AddSolidBox(Inside(side, Vec3d(0.0f, -kOpeningHalfExtent - 0.25f, -4.0f)), Vec3d(4.0f, 0.25f, 4.0f),
                        Turned(side));
    }

    // As one walks at `walk`: with its ground, falling where it has none.
    void StepStanding(EntityId character, const Vec3d& walk = Vec3d::Zero())
    {
        Step();
        const bool stands = Support(character).Kind == SupportKind::Stable;
        const float fallen = std::as_const(Runtime.Entities()).TryGet<KinematicState>(character)->Velocity.Y;
        const Vec3d gravity = WorldGravityOf(Runtime.Entities()).Acceleration();
        Tick(character, walk + (stands ? Support(character).SurfaceVelocity
                                       : Vec3d(0.0f, fallen, 0.0f) + gravity * kDt));
    }

    PhysicsQueries Queries() const { return PhysicsQueries(Physics); }
};

// A box across the opening whose body is on `side`, that reaches `reach` out of the other end.
Box ReachingOut(In side, float reach, const Vec3d& half, float mass)
{
    return { .Side = side, .At = Vec3d(0.0f, 0.0f, reach - half.Z), .Half = half, .Mass = mass };
}

// How one walks up to what sticks out of a door, in that door's axes.
struct Approach
{
    const char* Name;
    Vec3d From;
    Vec3d Way;
};

constexpr float kReach = 0.6f;
const Vec3d kCrateHalf(0.5f, 0.5f, 0.65f); // its middle is just in front of its own door
const Approach kApproaches[] = {
    { "head on", Vec3d(0.0f, 0.0f, -1.5f), Vec3d(0.0f, 0.0f, 1.0f) },
    { "from the side", Vec3d(1.5f, 0.0f, -0.35f), Vec3d(-1.0f, 0.0f, 0.0f) },
};

// Between the capsule's side and the face it walks into.
float GapTo(const Approach& approach, const Vec3d& character)
{
    const float face = approach.Way.X != 0.0f ? kCrateHalf.X : kReach;
    return -character.Dot(approach.Way) - face - kBody.Radius;
}
} // namespace

TEST(LinkImage, WhatSticksOutStopsWhoWalksIntoIt)
{
    float worst = 0.0f;
    for (const float degrees : kTurns)
        for (const In side : kBothSides)
            for (const Approach& approach : kApproaches)
            {
                SCOPED_TRACE(std::to_string(degrees) + " " + approach.Name);
                Walkers rooms(WallsTurned(degrees));
                (void)rooms.Add(ReachingOut(Opposite(side), kReach, kCrateHalf, kImmovable));
                const EntityId walker = rooms.Walker(side, approach.From);
                const Vec3d velocity = rooms.Turned(side).RotateVector(approach.Way * 2.0f);
                for (int tick = 0; tick < 90; ++tick)
                {
                    rooms.StepWith(walker, velocity);
                    EXPECT_GT(GapTo(approach, rooms.Local(side, walker)), 0.0f);
                }
                const float off = std::abs(GapTo(approach, rooms.Local(side, walker)) - kBody.SkinWidth);
                worst = std::max(worst, off);
                EXPECT_LT(off, 0.02f);
            }
    std::cout << "[ measured ] " << worst << " m off its skin\n";
}

namespace
{
struct Pushed
{
    Vec3d Moved = Vec3d::Zero(); // in half a second, as the hall sees it
    Vec3d FirstVelocity = Vec3d::Zero();
    Vec3d MovedWhereItIs = Vec3d::Zero();
};

// One in the hall walks at 1 m/s into a 10 kg crate for half a second. The crate reaches through from the room, or
// stands in the hall where that would put it.
Pushed PushTheCrate(Walkers& rooms, const Approach& approach, bool throughTheLink)
{
    rooms.AddFloors();
    Box crate = ReachingOut(In::Room, kReach, kCrateHalf, 10.0f);
    // Without a link in the way it stands well out from the wall, and so does who walks into it.
    const Vec3d out(0.0f, 0.0f, throughTheLink ? 0.0f : -3.0f);
    if (!throughTheLink)
        crate = { .Side = In::Hall, .At = Vec3d(0.0f, 0.0f, kCrateHalf.Z - kReach) + out, .Half = kCrateHalf };
    crate.At.Y = kCrateHalf.Y - LinkedRooms::kOpeningHalfExtent;
    crate.GravityScale = 1.0f;
    const EntityId pushed = rooms.Add(crate);
    const float gap = kBody.SkinWidth + 0.001f;
    const float along = (approach.Way.X != 0.0f ? kCrateHalf.X : kReach) + kBody.Radius + gap;
    const Vec3d beside = approach.From + approach.Way * -approach.From.Dot(approach.Way);
    const Vec3d onTheFloor(0.0f, kStand - LinkedRooms::kOpeningHalfExtent, 0.0f);
    const EntityId walker = rooms.Walker(In::Hall, beside - approach.Way * along + out + onTheFloor);
    rooms.Step(30);
    const Vec3d began = rooms.PoseInTheHall(pushed).Position;
    const Vec3d beganWhereItIs = rooms.Centre(pushed);
    Pushed result;
    for (int tick = 0; tick < 30; ++tick)
    {
        rooms.StepStanding(walker, rooms.Faces.HallRotation.RotateVector(approach.Way));
        if (result.FirstVelocity.Magnitude() < 0.1f)
            result.FirstVelocity = rooms.VelocityInTheHall(pushed);
    }
    result.Moved = rooms.PoseInTheHall(pushed).Position - began;
    result.MovedWhereItIs = rooms.Centre(pushed) - beganWhereItIs;
    return result;
}
} // namespace

TEST(LinkImage, WhoWalksIntoItPushesTheBodyBackThroughTheLink)
{
    float leastMoved = 100.0f;
    float worstAngle = 0.0f;
    float worstDifference = 0.0f;
    for (const float degrees : kTurns)
        for (const Approach& approach : kApproaches)
        {
            SCOPED_TRACE(std::to_string(degrees) + " " + approach.Name);
            Walkers rooms(WallsTurned(degrees));
            const Pushed pushed = PushTheCrate(rooms, approach, true);
            Walkers withoutALink(WallsTurned(degrees));
            const Pushed plain = PushTheCrate(withoutALink, approach, false);
            const Vec3d way = rooms.Faces.HallRotation.RotateVector(approach.Way);
            const float moved = pushed.Moved.Dot(way);
            leastMoved = std::min(leastMoved, moved);
            EXPECT_GT(moved, 0.05f);
            worstAngle = std::max(worstAngle, DegreesBetween(pushed.FirstVelocity, way));
            // Pushed off its middle it turns, and what pushes it slides along it.
            if (approach.Way.X == 0.0f)
                worstAngle = std::max(worstAngle, DegreesBetween(pushed.MovedWhereItIs,
                                                                 rooms.Door().BToA.Rotation.RotateVector(way)));
            worstDifference = std::max(worstDifference, std::abs(moved / plain.Moved.Dot(way) - 1.0f));
        }
    EXPECT_LT(worstAngle, 2.0f);
    // The backend may push a body itself more than once in a move.
    EXPECT_LT(worstDifference, 0.15f);
    std::cout << "[ measured ] moved " << leastMoved << " m or more, " << worstAngle << " degrees off, "
              << 100.0f * worstDifference << " % less or more than in a room\n";
}

// Thrown at one who stands before the hall's door, from the room.
TEST(LinkImage, WhatFliesOutOfADoorStrikesByItsMass)
{
    constexpr float kThrown = 10.0f;
    constexpr float kMass = 60.0f;
    const float shared = kThrown * kMass / (kMass + kBody.Mass);
    const float middle = kStand - LinkedRooms::kOpeningHalfExtent;
    float worst = 0.0f;
    for (const float degrees : kTurns)
    {
        SCOPED_TRACE(degrees);
        Walkers rooms(WallsTurned(degrees));
        rooms.AddFloors();
        const EntityId crate = rooms.Add({ .Side = In::Room, .At = Vec3d(0.0f, middle, -2.0f),
                                           .Velocity = Vec3d(0.0f, 0.0f, kThrown), .Half = kCrateHalf, .Mass = kMass });
        const EntityId struck = rooms.Walker(In::Hall, Vec3d(0.0f, middle, -0.8f));
        for (int tick = 0; tick < 60 && rooms.Physics.CharacterBlows().empty(); ++tick)
            rooms.StepStanding(struck);
        ASSERT_EQ(rooms.Physics.CharacterBlows().size(), 1u);
        EXPECT_EQ(rooms.Physics.CharacterBlows()[0].Body, crate);
        EXPECT_TRUE(rooms.IsInTheRoom(crate)) << "it strikes with the half that is through";
        const Vec3d expected = rooms.Faces.HallRotation.RotateVector(Vec3d(0.0f, 0.0f, -shared));
        const Vec3d gained = std::as_const(rooms.Runtime.Entities()).TryGet<KinematicState>(struck)->Velocity;
        worst = std::max({ worst, Vec3d::Distance(Vec3d(gained.X, 0.0f, gained.Z), expected),
                           Vec3d::Distance(rooms.VelocityInTheHall(crate), expected) });
    }
    EXPECT_LT(worst, 0.05f * shared);
    std::cout << "[ measured ] at most " << worst << " m/s from what their masses give\n";
}

namespace
{
constexpr float kStickingUp = 0.3f;
const Vec3d kPostHalf(0.4f, 0.4f, 0.5f);

// One who stands on what sticks up out of the hall's floor.
struct StandingOnIt : Walkers
{
    StandingOnIt(float degrees, float mass, const Vec3d& velocity = Vec3d::Zero())
        : Walkers(OutOfAFloor(degrees))
    {
        Box post = ReachingOut(In::Room, kStickingUp, kPostHalf, mass);
        post.At += velocity * -0.5f;
        post.Velocity = velocity;
        post.SurfaceKind = kStone;
        post.Friction = kSlippery;
        Post = Add(post);
        Step();
        const Vec3d over = Local(In::Hall, PoseInTheHall(Post).Position);
        Stander = Walker(In::Hall, Vec3d(over.X, over.Y, -(kStickingUp + kStand)));
    }

    Vec3d OnThePost() { return Centre(Stander) - PoseInTheHall(Post).Position; }

    EntityId Post{};
    EntityId Stander{};
};
} // namespace

TEST(LinkImage, OneStandsOnWhatSticksUpOutOfAFloor)
{
    float worst = 0.0f;
    for (const float degrees : kTurns)
    {
        SCOPED_TRACE(degrees);
        StandingOnIt rooms(degrees, kImmovable);
        const Vec3d began = rooms.OnThePost();
        for (int tick = 0; tick < 120; ++tick)
        {
            rooms.StepStanding(rooms.Stander);
            worst = std::max(worst, Vec3d::Distance(rooms.OnThePost(), began));
        }
        EXPECT_EQ(rooms.Support(rooms.Stander).Kind, SupportKind::Stable);
        EXPECT_EQ(rooms.Support(rooms.Stander).Surface, rooms.Post);
        EXPECT_EQ(rooms.Support(rooms.Stander).SurfaceKind, kStone);
        EXPECT_FLOAT_EQ(rooms.Support(rooms.Stander).SurfaceFriction, kSlippery);
        EXPECT_GT(rooms.Support(rooms.Stander).Normal.Y, 0.999f);
    }
    EXPECT_LT(worst, 0.02f);
    std::cout << "[ measured ] moved " << worst << " m\n";
}

TEST(LinkImage, OneRidesWhatMoves)
{
    float worst = 0.0f;
    for (const float degrees : kTurns)
        for (const Vec3d& velocity : { Vec3d(1.0f, 0.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f) })
        {
            SCOPED_TRACE(degrees);
            StandingOnIt rooms(degrees, kImmovable, velocity);
            for (int tick = 0; tick < 5; ++tick)
                rooms.StepStanding(rooms.Stander);
            const Vec3d began = rooms.OnThePost();
            const Vec3d stoodAt = rooms.Centre(rooms.Stander);
            for (int tick = 0; tick < 60; ++tick)
                rooms.StepStanding(rooms.Stander);
            EXPECT_NEAR(Vec3d::Distance(rooms.Centre(rooms.Stander), stoodAt), 1.0f, 0.02f);
            worst = std::max(worst, Vec3d::Distance(rooms.OnThePost(), began));
        }
    EXPECT_LT(worst, 0.02f);
    std::cout << "[ measured ] slipped " << worst << " m\n";
}

// Nothing holds the post up, so it goes down at what the weight gives it.
TEST(LinkImage, WhoStandsOnItPressesOnTheBody)
{
    constexpr float kMass = 1000.0f;
    for (const float degrees : kTurns)
    {
        SCOPED_TRACE(degrees);
        StandingOnIt rooms(degrees, kMass);
        rooms.StepStanding(rooms.Stander);
        const Vec3d before = rooms.VelocityInTheHall(rooms.Post);
        for (int tick = 0; tick < 20; ++tick)
            rooms.StepStanding(rooms.Stander);
        rooms.Step();
        const Vec3d gained = rooms.VelocityInTheHall(rooms.Post) - before;
        const Vec3d weight = WorldGravityOf(rooms.Runtime.Entities()).Acceleration() * CharacterMoverConfig{}.Mass;
        const Vec3d expected = weight * (20.0f * kDt / kMass);
        EXPECT_NEAR(Vec3d::Distance(gained, expected), 0.0f, 0.1f * expected.Magnitude())
            << gained.Y << " for " << expected.Y;
    }
}

TEST(LinkImage, OneBehindTheWallIsNotStoppedByWhatIsPastTheLink)
{
    constexpr float kBehind = 0.85f; // clear of the wall, which is half a metre thick
    float worst = 0.0f;
    for (const float degrees : kTurns)
        for (const In side : kBothSides)
        {
            SCOPED_TRACE(std::to_string(degrees) + (side == In::Room ? " in the room" : " in the hall"));
            Walkers rooms(WallsTurned(degrees));
            // Long enough to reach that far behind both doors.
            (void)rooms.Add(ReachingOut(In::Room, 1.2f, Vec3d(0.25f, 0.25f, 1.25f), kImmovable));
            const EntityId walker = rooms.Walker(side, Vec3d(-2.0f, 0.0f, kBehind));
            const Vec3d velocity = rooms.Turned(side).RotateVector(Vec3d(2.0f, 0.0f, 0.0f));
            for (int tick = 0; tick < 120; ++tick)
                rooms.StepWith(walker, velocity);
            ASSERT_EQ(rooms.Physics.LinkImageCount(), 1u);
            worst = std::max(worst, Vec3d::Distance(rooms.Local(side, walker), Vec3d(2.0f, 0.0f, kBehind)));
        }
    EXPECT_LT(worst, 0.01f);
    std::cout << "[ measured ] " << worst << " m from where nothing stops it\n";
}

namespace
{
// The most that how far something goes in a step changes from one step to the next.
class JumpMeter
{
public:
    void See(const Vec3d& at)
    {
        const Vec3d step = at - Last;
        if (Seen > 1)
            Worst = std::max(Worst, Vec3d::Distance(step, LastStep));
        Last = at;
        LastStep = step;
        ++Seen;
    }

    float Worst = 0.0f;

private:
    Vec3d Last = Vec3d::Zero();
    Vec3d LastStep = Vec3d::Zero();
    int Seen = 0;
};

constexpr float kSlow = 0.5f;
} // namespace

// It comes out of the hall's door and pushes who stands there ahead of it.
TEST(LinkImage, NeitherJumpsWhereTheBodyCrossesTowardsOneAgainstIt)
{
    float worst = 0.0f;
    for (const float degrees : kTurns)
    {
        SCOPED_TRACE(degrees);
        Walkers rooms(WallsTurned(degrees));
        const Vec3d half(0.25f, 0.25f, 0.5f);
        const EntityId crate = rooms.Add({ .At = Vec3d(0.0f, 0.0f, -0.25f), .Velocity = Vec3d(0.0f, 0.0f, kSlow),
                                           .Half = half, .Mass = kImmovable });
        const EntityId stander = rooms.Walker(In::Hall, Vec3d(0.0f, 0.0f, -(0.25f + kBody.Radius + 0.05f)));
        JumpMeter ofStander;
        JumpMeter ofCrate;
        for (int tick = 0; tick < 60; ++tick)
        {
            rooms.StepWith(stander, Vec3d::Zero());
            ofStander.See(rooms.Centre(stander));
            ofCrate.See(rooms.PoseInTheHall(crate).Position);
            const float gap = -rooms.Local(In::Hall, stander).Z - (rooms.Out(crate) + half.Z) - kBody.Radius;
            EXPECT_GT(gap, 0.0f) << tick;
        }
        EXPECT_EQ(rooms.Crossings(crate), 1u);
        EXPECT_LT(rooms.Local(In::Hall, stander).Z, -0.9f) << "pushed ahead of it";
        worst = std::max({ worst, ofStander.Worst, ofCrate.Worst });
    }
    EXPECT_LT(worst, 0.01f);
    std::cout << "[ measured ] jump " << worst << " m\n";
}

// They push it through and go on pushing what is left on their side.
TEST(LinkImage, NeitherJumpsWhereOnePushesTheBodyThrough)
{
    float worst = 0.0f;
    float widest = 0.0f;
    for (const float degrees : kTurns)
    {
        SCOPED_TRACE(degrees);
        Walkers rooms(WallsTurned(degrees));
        rooms.AddFloors();
        const float floor = -LinkedRooms::kOpeningHalfExtent;
        const Vec3d half(0.25f, 0.5f, 0.8f);
        const EntityId crate =
            rooms.Add({ .At = Vec3d(0.0f, floor + half.Y, -0.4f), .Half = half, .GravityScale = 1.0f });
        const EntityId pusher =
            rooms.Walker(In::Room, Vec3d(0.0f, floor + kStand, -(0.4f + half.Z + kBody.Radius + 0.025f)));
        rooms.Step(30);
        const Vec3d walk = rooms.Faces.RoomRotation.RotateVector(Vec3d(0.0f, 0.0f, 1.0f));
        JumpMeter ofPusher;
        JumpMeter ofCrate;
        for (int tick = 0; tick < 54; ++tick)
        {
            rooms.StepStanding(pusher, walk);
            if (tick < 10)
                continue; // it is still being brought up to their speed
            ofPusher.See(rooms.Centre(pusher));
            ofCrate.See(rooms.PoseInTheHall(crate).Position);
            const float gap = -rooms.Local(In::Room, pusher).Z - (half.Z - rooms.Out(crate)) - kBody.Radius;
            EXPECT_GT(gap, 0.0f) << tick;
            widest = std::max(widest, gap);
        }
        EXPECT_EQ(rooms.Crossings(crate), 1u);
        EXPECT_EQ(rooms.Physics.LinkImageCount(), 2u) << "of the crate and of who pushes it";
        worst = std::max({ worst, ofPusher.Worst, ofCrate.Worst });
    }
    EXPECT_LT(widest, kBody.SkinWidth + 0.02f) << "pushed all the way";
    EXPECT_LT(worst, 0.01f);
    std::cout << "[ measured ] jump " << worst << " m, at most " << widest << " m apart\n";
}

TEST(LinkImage, NeitherJumpsWhereTheBodyOneStandsOnCrosses)
{
    float worst = 0.0f;
    for (const float degrees : kTurns)
        for (const bool rises : { false, true })
        {
            SCOPED_TRACE(std::to_string(degrees) + (rises ? " rises" : " sinks"));
            Walkers rooms(OutOfAFloor(degrees));
            // Its middle a quarter of a metre short of crossing.
            const float below = rises ? 0.25f : -0.25f;
            const float speed = rises ? kSlow : -kSlow;
            Box post{ .Side = rises ? In::Room : In::Hall, .Half = kPostHalf, .Mass = kImmovable };
            post.At = Vec3d(0.0f, 0.0f, -0.25f);
            post.Velocity = Vec3d(0.0f, 0.0f, kSlow);
            const EntityId crate = rooms.Add(post);
            rooms.Step();
            const float top = kPostHalf.Z - below + speed * kDt;
            const EntityId stander = rooms.Walker(In::Hall, Vec3d(0.0f, 0.0f, -(top + kStand)));
            JumpMeter ofStander;
            JumpMeter ofCrate;
            for (int tick = 0; tick < 48; ++tick)
            {
                rooms.StepStanding(stander);
                if (tick < 10)
                    continue; // one that sinks has to be caught up with
                EXPECT_EQ(rooms.Support(stander).Kind, SupportKind::Stable) << tick;
                EXPECT_EQ(rooms.Support(stander).Surface, crate) << tick;
                ofStander.See(rooms.Centre(stander));
                ofCrate.See(rooms.PoseInTheHall(crate).Position);
            }
            EXPECT_EQ(rooms.Crossings(crate), 1u);
            worst = std::max({ worst, ofStander.Worst, ofCrate.Worst });
        }
    EXPECT_LT(worst, 0.01f);
    std::cout << "[ measured ] jump " << worst << " m\n";
}

TEST(LinkImage, OneWhoIsExcludedFromTheBodyPassesThroughWhatSticksOut)
{
    Walkers rooms(WallsTurned(90.0f));
    const EntityId crate = rooms.Add(ReachingOut(In::Room, kReach, kCrateHalf, kImmovable));
    const EntityId walker = rooms.Walker(In::Hall, Vec3d(1.5f, 0.0f, -0.35f));
    rooms.Step();
    rooms.Physics.ExcludePair(rooms.Movers.BodyOf(rooms.Runtime.Entities(), walker), rooms.BodyOf(crate));
    for (int tick = 0; tick < 90; ++tick)
        rooms.StepWith(walker, rooms.Faces.HallRotation.RotateVector(Vec3d(-2.0f, 0.0f, 0.0f)));
    EXPECT_NEAR(rooms.Local(In::Hall, walker).X, -1.5f, 0.01f);
}

TEST(LinkImage, ThereIsOneOnlyWhileABodyIsAtItsOpening)
{
    Walkers rooms(WallsTurned(90.0f));
    const EntityId crate = rooms.Add({ .At = Vec3d(0.0f, 0.0f, -1.0f), .Velocity = Vec3d(0.0f, 0.0f, 1.0f) });
    rooms.Step();
    ASSERT_EQ(rooms.AtApertures.OpeningOf(crate), nullptr);
    EXPECT_EQ(rooms.Physics.LinkImageCount(), 0u);
    const std::uint32_t bodies = rooms.Physics.BodyCount();
    rooms.Step(35);
    ASSERT_NE(rooms.AtApertures.OpeningOf(crate), nullptr);
    EXPECT_EQ(rooms.Physics.LinkImageCount(), 1u) << "in front of the opening it was given";
    rooms.Step(20);
    EXPECT_EQ(rooms.Physics.LinkImageCount(), 1u);
    EXPECT_EQ(rooms.Physics.BodyCount(), bodies) << "an image is not counted";
    rooms.Step(15);
    EXPECT_EQ(rooms.Crossings(crate), 1u);
    EXPECT_EQ(rooms.Physics.LinkImageCount(), 1u) << "what is left on the near side";
    rooms.Step(60);
    EXPECT_EQ(rooms.Physics.LinkImageCount(), 0u);

    const EntityId second = rooms.Add(ReachingOut(In::Room, 0.2f, Vec3d(0.25f, 0.25f, 0.25f), 10.0f));
    rooms.Step();
    ASSERT_EQ(rooms.Physics.LinkImageCount(), 1u);
    rooms.Physics.TeleportBody(rooms.BodyOf(second), rooms.InTheRoom(Vec3d(0.0f, 0.0f, -4.0f)),
                               rooms.Faces.RoomRotation);
    EXPECT_EQ(rooms.Physics.LinkImageCount(), 0u) << "at once";
}

namespace
{
// As the hall sees it, wherever it is.
Vec3d InTheHallsView(Walkers& rooms, EntityId character)
{
    const Vec3d at = rooms.Centre(character);
    const bool isInTheRoom = rooms.Runtime.Entities().GetEntityPartition(character) == rooms.PartitionOf(kRoom);
    return isInTheRoom ? rooms.Door().AToB.TransformPoint(at) : at;
}
float Apart(Walkers& rooms, EntityId a, EntityId b)
{
    return (InTheHallsView(rooms, a) - InTheHallsView(rooms, b)).Magnitude();
}
// From the plane to the middle of one who stands in front of a door: in it, against it, and clear of it by less than
// another reaches in.
constexpr float kAhead[] = { 0.05f, 0.2f, 0.4f, 0.55f };
} // namespace

TEST(LinkImage, OneWhoStandsAtTheFarEndStopsWhoComesThrough)
{
    for (const float degrees : kTurns)
        for (const float ahead : kAhead)
            for (const In side : kBothSides)
            {
                SCOPED_TRACE(std::to_string(degrees) + " " + std::to_string(ahead));
                Walkers rooms(WallsTurned(degrees));
                const EntityId stands = rooms.Traveller(Opposite(side), Vec3d(0.0f, 0.0f, -ahead));
                const EntityId walks = rooms.Traveller(side, Vec3d(0.0f, 0.0f, -1.5f));
                const Vec3d stood = rooms.Centre(stands);
                float nearest = 10.0f;
                float moved = 0.0f;
                for (int tick = 0; tick < 90; ++tick)
                {
                    rooms.StepBoth(walks, rooms.Into(side, 4.0f), stands, Vec3d::Zero());
                    nearest = std::min(nearest, Apart(rooms, stands, walks));
                    moved = std::max(moved, (rooms.Centre(stands) - stood).Magnitude());
                }
                EXPECT_GT(nearest, 2.0f * kBody.Radius);
                EXPECT_LT(Apart(rooms, stands, walks), 2.0f * kBody.Radius + 0.05f);
                EXPECT_LT(moved, 0.001f) << "nobody is shoved";
            }
}

TEST(LinkImage, TwoWhoWalkIntoOneDoorFromBothEndsStop)
{
    for (const float degrees : kTurns)
    {
        SCOPED_TRACE(degrees);
        Walkers rooms(WallsTurned(degrees));
        const EntityId a = rooms.Traveller(In::Room, Vec3d(0.0f, 0.0f, -1.5f));
        const EntityId b = rooms.Traveller(In::Hall, Vec3d(0.0f, 0.0f, -1.5f));
        float nearest = 10.0f;
        for (int tick = 0; tick < 90; ++tick)
        {
            rooms.StepBoth(a, rooms.Into(In::Room, 4.0f), b, rooms.Into(In::Hall, 4.0f));
            nearest = std::min(nearest, Apart(rooms, a, b));
        }
        EXPECT_GT(nearest, 2.0f * kBody.Radius);
    }
}

TEST(LinkImage, ADoorIsFreeAgainOnceWhoStoodThereHasGone)
{
    Walkers rooms(WallsTurned(90.0f));
    const EntityId stands = rooms.Traveller(In::Hall, Vec3d(0.0f, 0.0f, -0.2f));
    const EntityId walks = rooms.Traveller(In::Room, Vec3d(0.0f, 0.0f, -1.5f));
    const auto walk = [&](const Vec3d& stander) {
        for (int tick = 0; tick < 60; ++tick)
            rooms.StepBoth(walks, rooms.Into(In::Room, 4.0f), stands, rooms.Turned(In::Hall).RotateVector(stander));
    };
    walk(Vec3d::Zero());
    EXPECT_EQ(rooms.Crossings(walks), 0u);
    walk(Vec3d(3.0f, 0.0f, 0.0f));
    EXPECT_EQ(rooms.Crossings(walks), 1u);
}

TEST(LinkImage, AQueryPassesOverTheImageOfACharacter)
{
    Walkers rooms(WallsTurned(90.0f));
    const EntityId stands = rooms.Traveller(In::Hall, Vec3d(0.0f, 0.0f, -0.1f));
    rooms.Step();
    rooms.Tick(stands, Vec3d::Zero());
    ASSERT_EQ(rooms.Physics.LinkImageCount(), 1u);
    const Vec3d way = rooms.Turned(In::Room).RotateVector(Vec3d(-1.0f, 0.0f, 0.0f));
    EXPECT_FALSE(rooms.Queries().Raycast(rooms.InTheRoom(Vec3d(1.0f, 0.0f, -0.1f)), way, 2.0f).Hit);
}

TEST(LinkImage, WhoComesThroughStopsAtACrateJustPastTheDoor)
{
    for (const float past : { 0.05f, 0.15f })
    {
        SCOPED_TRACE(past);
        Walkers rooms(WallsTurned(90.0f));
        const Vec3d half(0.3f, 0.6f, 0.3f);
        const Vec3d at(0.0f, 0.0f, -half.Z - past);
        (void)rooms.Add({ .Side = In::Hall, .At = at, .Half = half, .Mass = kImmovable });
        const EntityId walks = rooms.Traveller(In::Room, Vec3d(0.0f, 0.0f, -1.5f));
        for (int tick = 0; tick < 60; ++tick)
            rooms.StepWith(walks, rooms.Into(In::Room, 4.0f));
        EXPECT_NEAR(rooms.Local(In::Room, walks).Z, past - kBody.Radius - kBody.SkinWidth, 0.01f);
        EXPECT_EQ(rooms.Crossings(walks), 0u);
    }
}

// Another machine moves the crate and carries it across. Here it shows at the far end, and nothing is decided about it.
TEST(LinkImage, OneThatIsFollowedStopsWhoWalksIntoItAndIsLeftWhereItIsTold)
{
    for (const float degrees : kTurns)
        for (const In side : kBothSides)
        {
            SCOPED_TRACE(degrees);
            Walkers rooms(WallsTurned(degrees));
            World& world = rooms.Runtime.Entities();
            world.SetResource(SimulationAuthority{ .Authoritative = false });
            const EntityId crate = rooms.Add(ReachingOut(Opposite(side), kReach, kCrateHalf, kImmovable));
            const EntityId walker = rooms.Walker(side, kApproaches[0].From);
            world.SetResource(PredictedSimulation{ .Entity = walker });
            for (int tick = 0; tick < 90; ++tick)
                rooms.StepWith(walker, rooms.Into(side, 2.0f));
            EXPECT_EQ(rooms.Physics.LinkImageCount(), 2u) << "the crate and the walker";
            EXPECT_NEAR(GapTo(kApproaches[0], rooms.Local(side, walker)), kBody.SkinWidth, 0.02f);

            // Told past the plane, as it is until the crossing itself arrives.
            const Vec3d beyond = rooms.Inside(Opposite(side), Vec3d(0.0f, 0.0f, 0.1f));
            world.TryGet<LocalTransform>(crate)->Value.Position = beyond;
            world.TryGet<WorldTransform>(crate)->Value.Position = beyond;
            rooms.Step(5);
            EXPECT_EQ(rooms.Crossings(crate), 0u);
            EXPECT_EQ(rooms.Centre(crate), beyond) << "not put back in front";
            EXPECT_LT((rooms.Physics.GetBodyTransform(rooms.BodyOf(crate)).Position - beyond).Magnitude(), 1.0e-4f);
        }
}

TEST(LinkImage, WhatWakesWhatIsNearAnImageWakesTheBody)
{
    Walkers rooms(WallsTurned(90.0f));
    const EntityId crate = rooms.Add(ReachingOut(In::Room, 0.3f, Vec3d(0.25f, 0.25f, 0.4f), 10.0f));
    rooms.Step(120);
    ASSERT_FALSE(rooms.Physics.IsBodyActive(rooms.BodyOf(crate)));
    ASSERT_EQ(rooms.Physics.LinkImageCount(), 1u) << "asleep too";
    rooms.Physics.WakeBodiesNear(
        Aabb3d::FromCenterHalfExtent(rooms.InTheHall(Vec3d(0.0f, 0.0f, -0.4f)), Vec3d(0.1f, 0.1f, 0.1f)));
    EXPECT_TRUE(rooms.Physics.IsBodyActive(rooms.BodyOf(crate)));
}

TEST(LinkImage, AWorldFullOfBodiesGoesOnWithoutIt)
{
    PhysicsWorldConfig config;
    config.MaxBodies = 1;
    PhysicsWorld world(config);
    BodyDesc crate;
    crate.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f));
    crate.Motion = BodyMotion::Dynamic;
    crate.Layer = CollisionLayer::Moving;
    crate.GravityScale = 0.0f;
    const PhysicsBodyId body = world.AddBody(crate);
    ASSERT_TRUE(body.IsValid());
    const Transform3f away{ Vec3d(40.0f, 0.0f, 0.0f), Quatf::Identity(), Vec3d::One() };
    ApertureFrame exit;
    exit.Origin = away.Position;
    const BodyInOpening opening[] = { { .Body = body, .At = { kDoor, DockSide::A }, .Exit = { exit, away } } };
    world.SetBodiesInOpenings(opening);
    world.Step(kDt);
    EXPECT_EQ(world.LinkImageCount(), 0u);
    EXPECT_EQ(world.GetCapacityFailures().BodiesRefused, 1u);
    EXPECT_FALSE(PhysicsQueries(world).Raycast(away.Position + Vec3d(3.0f, 0.0f, 0.0f), -Vec3d::Right(), 6.0f).Hit);
    world.RemoveBody(body);
    world.Step(kDt);
    EXPECT_EQ(world.BodyCount(), 0u);
}

namespace
{
constexpr float kLongReach = 0.9f;
const Vec3d kLongHalf(0.25f, 0.25f, 1.0f);
constexpr float kBallRadius = 0.05f;

// A crate that reaches out of the hall's door from the room, and behind each wall a slab across the way of a query
// past where the crate would be, were it in that place. The slab moves, as the backend looks for what does in the
// order of the way: had the half that is not there ended the search, it would not be found.
struct Traced : Walkers
{
    explicit Traced(const Facing& facing)
        : Walkers(facing)
        , Crate(Add(ReachingOut(In::Room, kLongReach, kLongHalf, 10.0f)))
    {
        for (const In side : kBothSides)
        {
            BodyDesc slab;
            slab.Shape = CollisionShape::MakeBox(Vec3d(0.1f, 1.0f, 0.4f));
            slab.Position = Inside(side, Vec3d(-1.0f, 0.0f, 1.0f));
            slab.Rotation = Turned(side);
            slab.Motion = BodyMotion::Kinematic;
            slab.Layer = CollisionLayer::Moving;
            slab.UserData = PackEntity(kSlab);
            (void)Physics.AddBody(slab);
        }
        Step(2);
        EXPECT_EQ(Physics.LinkImageCount(), 1u);
    }

    RaycastHit Ray(In side, const Vec3d& from, const Vec3d& way, const PhysicsQueryFilter& filter = {})
    {
        return Queries().Raycast(Inside(side, from), Turned(side).RotateVector(way), 4.0f, filter);
    }
    ShapeSweepHit Ball(In side, const Vec3d& from, const Vec3d& way, const PhysicsQueryFilter& filter = {},
                       float radius = kBallRadius)
    {
        return Queries().SweepShape(CollisionShape::MakeSphere(radius), Inside(side, from), Quatf::Identity(),
                                    Turned(side).RotateVector(way), 4.0f, filter);
    }
    bool Overlaps(In side, const Vec3d& at, float radius)
    {
        std::vector<EntityId> found;
        Queries().OverlapShape(CollisionShape::MakeSphere(radius), Inside(side, at), Quatf::Identity(), found);
        return std::ranges::find(found, Crate) != found.end();
    }

    static constexpr EntityId kSlab{ 901, 1 };
    EntityId Crate;
};

const Vec3d kAcross(-1.0f, 0.0f, 0.0f);
const Vec3d kIntoTheDoor(0.0f, 0.0f, 1.0f);
const Vec3d kOutOfTheDoor(0.0f, 0.0f, -1.0f);
const PhysicsQueryFilter kPropsOnly{ .Collision = { .Is = CollisionChannels::Prop,
                                                    .Meets = CollisionChannels::Prop } };

struct Struck
{
    Vec3d From;
    Vec3d Way;
    Vec3d At;     // where a ray meets it, in the door's axes
    Vec3d Facing; // the face it meets
};
} // namespace

TEST(LinkImage, ARayStrikesWhatSticksOutWhereItIsDrawn)
{
    const Struck struck[] = {
        { Vec3d(0.1f, 0.05f, -3.0f), kIntoTheDoor, Vec3d(0.1f, 0.05f, -kLongReach), kOutOfTheDoor },
        { Vec3d(2.0f, 0.1f, -0.5f), kAcross, Vec3d(0.25f, 0.1f, -0.5f), -kAcross },
    };
    float worst = 0.0f;
    for (const Facing& facing : WallsEveryWay())
    {
        Traced rooms(facing);
        for (const Struck& expected : struck)
        {
            SCOPED_TRACE(facing.Name);
            const RaycastHit hit = rooms.Ray(In::Hall, expected.From, expected.Way);
            ASSERT_TRUE(hit.Hit);
            EXPECT_EQ(hit.Entity, rooms.Crate);
            EXPECT_EQ(hit.SticksOutOf, (LocalCollisionKey{ kDoor, DockSide::B }));
            worst = std::max(worst, Vec3d::Distance(hit.Point, rooms.InTheHall(expected.At)));
            EXPECT_NEAR(hit.Normal.Dot(rooms.Faces.HallRotation.RotateVector(expected.Facing)), 1.0f, 1e-3f);

            const ShapeSweepHit swept = rooms.Ball(In::Hall, expected.From, expected.Way);
            ASSERT_TRUE(swept.Hit);
            EXPECT_EQ(swept.Entity, rooms.Crate);
            worst = std::max(worst, Vec3d::Distance(swept.Point, rooms.InTheHall(expected.At)));
        }
        EXPECT_TRUE(rooms.Overlaps(In::Hall, Vec3d(0.0f, 0.0f, -0.8f), 0.1f));
        const RaycastHit near = rooms.Ray(In::Room, Vec3d(0.0f, 0.0f, -3.0f), kIntoTheDoor);
        EXPECT_EQ(near.Entity, rooms.Crate);
        EXPECT_FALSE(near.SticksOutOf.has_value()) << "the body itself";
    }
    EXPECT_LT(worst, 1e-3f);
    std::cout << "[ measured ] " << worst << " m from where it is drawn\n";
}

TEST(LinkImage, AQueryBehindAWallGoesOnToWhatIsBehindIt)
{
    constexpr float kBehind = 0.75f;
    for (const Facing& facing : WallsEveryWay())
        for (const In side : kBothSides)
        {
            SCOPED_TRACE(std::string(facing.Name) + (side == In::Room ? " in the room" : " in the hall"));
            Traced rooms(facing);
            const Vec3d from(2.0f, 0.0f, kBehind);
            const Vec3d slabAt = rooms.Inside(side, Vec3d(-0.9f, 0.0f, kBehind));
            const RaycastHit hit = rooms.Ray(side, from, kAcross);
            EXPECT_EQ(hit.Entity, Traced::kSlab);
            EXPECT_NEAR(Vec3d::Distance(hit.Point, slabAt), 0.0f, 1e-3f);
            const ShapeSweepHit swept = rooms.Ball(side, from, kAcross);
            EXPECT_EQ(swept.Entity, Traced::kSlab);
            EXPECT_NEAR(Vec3d::Distance(swept.Point, slabAt), 0.0f, 1e-3f);
            EXPECT_FALSE(rooms.Overlaps(side, Vec3d(0.0f, 0.0f, kBehind), 0.2f));
        }
}

// Of what is wide enough to reach both sides of a wall, only what is in front of it counts.
TEST(LinkImage, AnOverlapAcrossAWallMeetsOnlyThePartInFront)
{
    for (const Facing& facing : WallsEveryWay())
        for (const In side : kBothSides)
        {
            SCOPED_TRACE(std::string(facing.Name) + (side == In::Room ? " in the room" : " in the hall"));
            Traced rooms(facing);
            for (const float at : { -0.9f, -0.3f, 0.0f, 0.6f })
                EXPECT_TRUE(rooms.Overlaps(side, Vec3d(0.0f, 0.0f, at), 1.5f)) << at;
            // Beside what is behind the wall, and short of what is in front.
            EXPECT_FALSE(rooms.Overlaps(side, Vec3d(1.25f, 0.0f, 0.8f), 1.05f));
        }
}

// Nothing stands behind these doors for a query that meets no level.
TEST(LinkImage, AQueryThatComesFromBehindADoorMeetsThePartInFront)
{
    for (const Facing& facing : WallsEveryWay())
        for (const In side : kBothSides)
        {
            SCOPED_TRACE(std::string(facing.Name) + (side == In::Room ? " in the room" : " in the hall"));
            Traced rooms(facing);
            const Vec3d from(0.1f, 0.0f, 2.0f);
            const RaycastHit hit = rooms.Ray(side, from, kOutOfTheDoor, kPropsOnly);
            ASSERT_TRUE(hit.Hit);
            EXPECT_EQ(hit.Entity, rooms.Crate);
            EXPECT_NEAR(Vec3d::Distance(hit.Point, rooms.Inside(side, Vec3d(0.1f, 0.0f, 0.0f))), 0.0f, 1e-3f);
            const ShapeSweepHit swept = rooms.Ball(side, from, kOutOfTheDoor, kPropsOnly);
            ASSERT_TRUE(swept.Hit);
            EXPECT_NEAR(swept.Fraction, (2.0f - kBallRadius) / 4.0f, 1e-3f) << "its front at the plane";
            EXPECT_FALSE(rooms.Ray(side, Vec3d(0.4f, 0.0f, 2.0f), kOutOfTheDoor, kPropsOnly).Hit) << "beside it";
        }
}

// A wide sweep may first touch the half that is not there, and then the half that is.
TEST(LinkImage, AWideSweepThatReachesPastTheDoorMeetsThePartInFront)
{
    constexpr float kRadius = 0.5f;
    constexpr float kMiddleBehind = 0.2f;
    const float reachAtThePlane = std::sqrt(kRadius * kRadius - kMiddleBehind * kMiddleBehind);
    for (const Facing& facing : WallsEveryWay())
        for (const In side : kBothSides)
        {
            SCOPED_TRACE(std::string(facing.Name) + (side == In::Room ? " in the room" : " in the hall"));
            Traced rooms(facing);
            const auto across = [&](float behind) {
                return rooms.Ball(side, Vec3d(2.0f, 0.0f, behind), kAcross, kPropsOnly, kRadius);
            };
            const ShapeSweepHit hit = across(kMiddleBehind);
            EXPECT_EQ(hit.Entity, rooms.Crate);
            EXPECT_NEAR(hit.Fraction * 4.0f, 2.0f - kLongHalf.X - reachAtThePlane, 1e-3f);
            EXPECT_NEAR(Vec3d::Distance(hit.Point, rooms.Inside(side, Vec3d(kLongHalf.X, 0.0f, 0.0f))), 0.0f, 2e-3f);
            EXPECT_NE(across(kRadius + 0.05f).Entity, rooms.Crate) << "all of it behind the wall";
        }
}

TEST(LinkImage, AQueryThatIgnoresTheBodyIgnoresItsImage)
{
    Traced rooms(WallsTurned(90.0f));
    const EntityId ignored[] = { rooms.Crate };
    EXPECT_FALSE(rooms.Ray(In::Hall, Vec3d(2.0f, 0.0f, -0.5f), kAcross, { .IgnoreEntities = ignored }).Hit);
}

TEST(LinkImage, AHitNamesWhatTheBodyIsMadeOf)
{
    Walkers rooms(WallsTurned(90.0f));
    Box stone = ReachingOut(In::Room, kLongReach, kLongHalf, 10.0f);
    stone.SurfaceKind = kStone;
    const EntityId crate = rooms.Add(stone);
    rooms.Step(2);
    const RaycastHit hit = rooms.Queries().Raycast(rooms.InTheHall(Vec3d(0.0f, 0.0f, -3.0f)),
                                                   rooms.Faces.HallRotation.RotateVector(kIntoTheDoor), 4.0f);
    EXPECT_EQ(hit.Entity, crate);
    EXPECT_EQ(hit.SurfaceKind, kStone);
}
