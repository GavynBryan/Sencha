// A frame carried around a closed loop of links comes back as the same bytes:
// docs/physics/rigid-bodies.md, "A frame's rounding".

#include <gtest/gtest.h>
#include <math/Angle.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <world/GravityFrame.h>

#include "../support/AngleBetween.h"
#include "GravityFrameChecks.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace
{
// A room standing at its own turn of the world, with the yaws, in degrees and measured in the room, that the
// door entered and the door left through face.
struct Room
{
    Vec3d PitchYawRoll = Vec3d::Zero();
    float EnteredYaw = 0.0f;
    float LeftYaw = 0.0f;
};

struct Loop
{
    const char* Name;
    std::vector<Room> Rooms;
};

ApertureFrame Door(const Room& room, float yaw)
{
    const Quatf stands = Quatf::FromPitchYawRollDegrees(room.PitchYawRoll);
    const Quatf faces = Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, yaw, 0.0f));
    return MakeApertureFrame(Transform3f{ Vec3d::Zero(), stands * faces, Vec3d::One() }, Vec2d{ 1.0f, 1.0f });
}

// The turns of the links from each room to the next, the last back to the first.
std::vector<Quatf> TurnsAround(const Loop& loop)
{
    std::vector<Quatf> turns;
    for (std::size_t i = 0; i < loop.Rooms.size(); ++i)
    {
        const Room& from = loop.Rooms[i];
        const Room& to = loop.Rooms[(i + 1) % loop.Rooms.size()];
        turns.push_back(ApertureMapping(Door(from, from.LeftYaw), Door(to, to.EnteredYaw)).Rotation);
    }
    return turns;
}

// Every link turns someone round by half a turn more than its doors differ by, so a loop closes when the yaws
// left by less those entered by, and a half turn per link, come to whole turns.
const std::vector<Loop> kLoops{
    { "there and back by a doorway that only yaws", { { {}, 0, 180 }, { { 0, 90, 0 }, 0, 180 } } },
    { "quarter turns of yaw", { { {}, 0, 180 }, { { 0, 90, 0 }, 0, 180 }, { { 0, 180, 0 }, 0, 180 },
                                { { 0, 270, 0 }, 0, 180 } } },
    { "a yaw of 37 degrees and back", { { {}, 0, 180 }, { { 0, 37, 0 }, 0, 180 } } },
    { "floor to wall and back", { { {}, 0, 180 }, { { 90, 0, 0 }, 0, 180 } } },
    { "floor, wall, ceiling, wall", { { {}, 0, 180 }, { { 90, 0, 0 }, 0, 180 }, { { 180, 0, 0 }, 0, 180 },
                                      { { 270, 0, 0 }, 0, 180 } } },
    { "floor to ceiling and back", { { {}, 0, 180 }, { { 0, 0, 180 }, 0, 180 } } },
    { "three walls and a yaw", { { {}, 0, 180 }, { { 90, 0, 0 }, 90, 270 }, { { 0, 0, 90 }, 90, 270 },
                                 { { 0, 90, 0 }, 0, 180 } } },
    { "45 degree slopes", { { {}, 0, 180 }, { { 45, 0, 0 }, 0, 180 }, { { 90, 0, 0 }, 0, 180 },
                            { { 45, 0, 0 }, 0, 180 } } },
    { "45 degree yaws", { { {}, 0, 180 }, { { 0, 45, 0 }, 0, 180 }, { { 0, 90, 0 }, 0, 180 },
                          { { 0, 135, 0 }, 0, 180 }, { { 0, 180, 0 }, 0, 180 } } },
    { "a wall entered at a 45 degree yaw", { { {}, 0, 180 }, { { 90, 45, 0 }, 45, 225 }, { { 0, 45, 90 }, 0, 180 } } },
};

constexpr int kLaps = 1000;

// The frame of something that walked from the first room, where it stood in `start`, to room `room`.
Quatf FrameIn(const std::vector<Quatf>& turns, std::size_t room, const Quatf& start = Quatf::Identity())
{
    Quatf frame = Canonical(start);
    for (std::size_t i = 0; i < room; ++i)
        frame = Canonical(turns[i] * frame);
    return frame;
}

Quatf AfterALap(const std::vector<Quatf>& turns, std::size_t room, Quatf frame)
{
    for (std::size_t i = 0; i < turns.size(); ++i)
        frame = Canonical(turns[(room + i) % turns.size()] * frame);
    return frame;
}
}

TEST(GravityFrameLoop, ClosedLoopsOfLinksReturnTheSameBytesFromEveryRoom)
{
    for (const Loop& loop : kLoops)
    {
        const std::vector<Quatf> turns = TurnsAround(loop);
        for (std::size_t room = 0; room < turns.size(); ++room)
        {
            SCOPED_TRACE(std::string(loop.Name) + " from room " + std::to_string(room));
            const Quatf start = FrameIn(turns, room);
            Quatf frame = start;
            for (int lap = 1; lap <= kLaps; ++lap)
            {
                frame = AfterALap(turns, room, frame);
                ASSERT_TRUE(SameBytes(frame, start)) << "after lap " << lap << ": " << frame << " from " << start;
            }
        }
    }
}

TEST(GravityFrameLoop, ALongLoopReturnsTheSameBytes)
{
    // Through every named loop in turn, 32 links, each back on the floor as it was.
    std::vector<Quatf> turns;
    for (const Loop& loop : kLoops)
        for (const Quatf& turn : TurnsAround(loop))
            turns.push_back(turn);
    ASSERT_EQ(turns.size(), 32u);
    Quatf frame = Canonical(Quatf::Identity());
    for (int lap = 1; lap <= kLaps; ++lap)
    {
        frame = AfterALap(turns, 0, frame);
        ASSERT_TRUE(SameBytes(frame, Quatf::Identity())) << "after lap " << lap << ": " << frame;
    }
}

// The limit: with no multiple of 45 degrees on the way round there is nothing to put the turn back to.
TEST(GravityFrameLoop, ALoopThatMeetsNoMultipleOf45DegreesKeepsItsRoundingAndAnExactUp)
{
    constexpr float kMostTurnedDegrees = 0.05f;
    const Quatf offAnyMultiple = Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 20.0f, 0.0f));
    for (const Loop& loop : kLoops)
    {
        const std::vector<Quatf> turns = TurnsAround(loop);
        for (std::size_t room = 0; room < turns.size(); ++room)
        {
            SCOPED_TRACE(std::string(loop.Name) + " from room " + std::to_string(room));
            const Quatf start = FrameIn(turns, room, offAnyMultiple);
            const Vec3d up = UpIn(start);
            const bool onAWorldAxis = std::max({ std::abs(up.X), std::abs(up.Y), std::abs(up.Z) }) == 1.0f;
            Quatf frame = start;
            float mostTurned = 0.0f;
            for (int lap = 1; lap <= kLaps; ++lap)
            {
                frame = AfterALap(turns, room, frame);
                mostTurned = std::max(mostTurned, ToDegrees(AngleBetween(frame, start)));
                ASSERT_TRUE(!onAWorldAxis || UpIn(frame) == up) << "after lap " << lap << ": " << UpIn(frame);
            }
            EXPECT_LT(mostTurned, kMostTurnedDegrees);
        }
    }
}

// Nor is there a world axis to put up back to where every room is a slope.
TEST(GravityFrameLoop, ALoopOfSlopesAloneKeepsItsRoundingInUpToo)
{
    constexpr float kMostTurnedDegrees = 0.05f;
    const std::vector<Quatf> turns = TurnsAround({ "slopes", { { { 30, 20, 0 }, 0, 180 }, { { 50, 20, 0 }, 0, 180 } } });
    const Quatf start = Canonical(Quatf::FromPitchYawRollDegrees(Vec3d(30.0f, 20.0f, 0.0f)));
    Quatf frame = start;
    float mostTurned = 0.0f;
    for (int lap = 1; lap <= kLaps; ++lap)
    {
        frame = AfterALap(turns, 0, frame);
        mostTurned = std::max(mostTurned, ToDegrees(AngleBetween(frame, start)));
    }
    EXPECT_FALSE(SameBytes(frame, start)) << "a loop of slopes closes now: say so in docs/physics/rigid-bodies.md";
    EXPECT_LT(mostTurned, kMostTurnedDegrees);
}
