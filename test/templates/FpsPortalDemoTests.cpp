#include "FpsApproachWalk.h"

#include <gtest/gtest.h>

#include <format>
#include <string>
#include <vector>

//=============================================================================
// The fps pawn walking into each aperture of the portal demo world
// (docs/renderer/linked-views.md, "Demo") through the template's real module
// and input path, from across the whole width it fits, not only its centre line.
//=============================================================================
#if !defined(TEST_FPS_MODULE_PATH)
TEST(FpsPortalDemo, RequiresTheFpsModule)
{
    GTEST_SKIP() << "fps is not in SENCHA_BUILD_TEMPLATES";
}
#else
using namespace FpsApproachWalk;

namespace
{
    constexpr const char* kWorld = "portal_demo";

    // An aperture as the pawn meets it: where its centre line starts, the
    // in-plane direction lateral offsets run along, and the input that walks in.
    struct ApertureApproach
    {
        std::string Name;
        Vec3d Start = Vec3d::Zero();
        Vec3d Lateral = Vec3d::Zero();
        // From the start towards the aperture.
        Vec3d Ahead = Vec3d::Zero();
        Hands Straight{};
        // Turns the walk slightly towards +Lateral.
        Hands Angled{};
        Hands AngledBack{};
        // Walks at 45 degrees towards +Lateral.
        Hands Diagonal{};
        Hands DiagonalBack{};
    };

    std::vector<Approach> AcrossTheWidth(const ApertureApproach& aperture)
    {
        std::vector<Approach> approaches;
        for (const float offset : { 0.0f, 0.3f, -0.3f, 0.5f, -0.5f, 0.65f, -0.65f, 0.7f, -0.7f })
            approaches.push_back(Approach{ .Name = std::format("{} offset {:+.2f}", aperture.Name, offset),
                                           .Start = aperture.Start + aperture.Lateral * offset,
                                           .Input = aperture.Straight });
        for (const float offset : { 0.5f, -0.5f })
        {
            approaches.push_back(Approach{ .Name = std::format("{} offset {:+.2f} angled out", aperture.Name, offset),
                                           .Start = aperture.Start + aperture.Lateral * offset,
                                           .Input = offset > 0.0f ? aperture.Angled : aperture.AngledBack });
            approaches.push_back(Approach{ .Name = std::format("{} offset {:+.2f} angled in", aperture.Name, offset),
                                           .Start = aperture.Start + aperture.Lateral * offset,
                                           .Input = offset > 0.0f ? aperture.AngledBack : aperture.Angled });
        }
        for (const float arrive : { 0.0f, 0.5f, -0.5f, 0.8f, -0.8f })
            for (const bool towardsPlus : { true, false })
            {
                const float travel = towardsPlus ? 1.5f : -1.5f;
                approaches.push_back(
                    Approach{ .Name = std::format("{} diagonal {} arriving {:+.2f}", aperture.Name,
                                                  towardsPlus ? "+" : "-", arrive),
                              .Start = aperture.Start + aperture.Ahead * 0.5f + aperture.Lateral * (arrive - travel),
                              .Input = towardsPlus ? aperture.Diagonal : aperture.DiagonalBack });
            }
        for (const float offset : { 0.0f, 0.7f })
            for (const int jumpAt : { 10, 90 })
                approaches.push_back(Approach{ .Name = std::format("{} offset {:+.2f} jumping at {}", aperture.Name,
                                                                   offset, jumpAt),
                                               .Start = aperture.Start + aperture.Lateral * offset,
                                               .Input = aperture.Straight,
                                               .JumpFrom = jumpAt,
                                               .JumpTo = jumpAt + 4 });
        return approaches;
    }

    void ExpectEveryApproachCrosses(const ApertureApproach& aperture)
    {
        const std::vector<Outcome> outcomes = WalkApproaches(kWorld, AcrossTheWidth(aperture));
        for (const Outcome& outcome : outcomes)
        {
            EXPECT_TRUE(outcome.Crossed) << outcome.Name << ": stopped at (" << outcome.End.X << ", " << outcome.End.Y
                                         << ", " << outcome.End.Z << ") phase "
                                         << static_cast<int>(outcome.Phase);
            if (!outcome.Crossed)
                continue;
            EXPECT_GT((outcome.End - outcome.Arrival).Magnitude(), 0.5f)
                << outcome.Name << ": arrived at (" << outcome.Arrival.X << ", " << outcome.Arrival.Y << ", "
                << outcome.Arrival.Z << ") and stayed at (" << outcome.End.X << ", " << outcome.End.Y << ", "
                << outcome.End.Z << ")";
            EXPECT_EQ(outcome.Phase, CrossingPhase::Clear) << outcome.Name << ": never cleared the exit";
        }
    }

    // The pawn faces north (-Z) at every start; stick X turns towards +X.
    constexpr float kTurn = 0.15f;
}

TEST(FpsPortalDemo, TheRoomArchCrossesFromAcrossItsWidth)
{
    ExpectEveryApproachCrosses({ .Name = "room arch",
                                 .Start = { 0.0f, 0.95f, -5.8f },
                                 .Lateral = { 1.0f, 0.0f, 0.0f },
                                 .Ahead = { 0.0f, 0.0f, -1.0f },
                                 .Straight = { .Forward = true },
                                 .Angled = { .StickX = kTurn, .StickY = 1.0f },
                                 .AngledBack = { .StickX = -kTurn, .StickY = 1.0f },
                                 .Diagonal = { .Forward = true, .Right = true },
                                 .DiagonalBack = { .Forward = true, .Left = true } });
}

TEST(FpsPortalDemo, TheRoomEndCrossesFromAcrossItsWidth)
{
    ExpectEveryApproachCrosses({ .Name = "room end",
                                 .Start = { 200.0f, 0.95f, 4.0f },
                                 .Lateral = { 1.0f, 0.0f, 0.0f },
                                 .Ahead = { 0.0f, 0.0f, 1.0f },
                                 .Straight = { .Back = true },
                                 .Angled = { .StickX = kTurn, .StickY = -1.0f },
                                 .AngledBack = { .StickX = -kTurn, .StickY = -1.0f },
                                 .Diagonal = { .Back = true, .Right = true },
                                 .DiagonalBack = { .Back = true, .Left = true } });
}

TEST(FpsPortalDemo, TheTurningArchCrossesFromAcrossItsWidth)
{
    ExpectEveryApproachCrosses({ .Name = "turning arch",
                                 .Start = { 10.0f, 0.95f, -3.8f },
                                 .Lateral = { 1.0f, 0.0f, 0.0f },
                                 .Ahead = { 0.0f, 0.0f, -1.0f },
                                 .Straight = { .Forward = true },
                                 .Angled = { .StickX = kTurn, .StickY = 1.0f },
                                 .AngledBack = { .StickX = -kTurn, .StickY = 1.0f },
                                 .Diagonal = { .Forward = true, .Right = true },
                                 .DiagonalBack = { .Forward = true, .Left = true } });
}

TEST(FpsPortalDemo, TheHallEndCrossesFromAcrossItsWidth)
{
    // Walking west, stick up turns towards -Z.
    ExpectEveryApproachCrosses({ .Name = "hall end",
                                 .Start = { 400.0f, 0.95f, 0.0f },
                                 .Lateral = { 0.0f, 0.0f, 1.0f },
                                 .Ahead = { -1.0f, 0.0f, 0.0f },
                                 .Straight = { .Left = true },
                                 .Angled = { .StickX = -1.0f, .StickY = -kTurn },
                                 .AngledBack = { .StickX = -1.0f, .StickY = kTurn },
                                 .Diagonal = { .Back = true, .Left = true },
                                 .DiagonalBack = { .Forward = true, .Left = true } });
}

// Out of the turning arch into the hall, then straight back the way it came:
// the moment it arrives, or a few frames on, it crosses back to the courtyard.
TEST(FpsPortalDemo, TurningStraightBackOutOfTheTurningArchCrossesBack)
{
    std::vector<Approach> approaches;
    for (const int leave : { 0, 1, 10 })
        for (const int rest : { 0, 30 })
            approaches.push_back(Approach{ .Name = std::format("leave {} rest {}", leave, rest),
                                           .Start = { 10.0f, 0.95f, -3.8f },
                                           .Input = { .Forward = true },
                                           .LeaveFrames = leave,
                                           .RestFrames = rest,
                                           .Return = Hands{ .Back = true } });
    for (const Outcome& outcome : WalkApproaches(kWorld, std::move(approaches)))
    {
        ASSERT_TRUE(outcome.Crossed) << outcome.Name;
        EXPECT_TRUE(outcome.CameBack) << outcome.Name << ": held at (" << outcome.End.X << ", " << outcome.End.Y
                                      << ", " << outcome.End.Z << ") phase " << static_cast<int>(outcome.Phase);
    }
}
#endif
