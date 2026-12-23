// What turns an aim through an opening, by how upright the opening it enters stands
// (docs/gameplay/relocation.md, "Aim").

#include "../support/AimThroughLink.h"
#include "../support/AngleBetween.h"

#include <gtest/gtest.h>
#include <math/Angle.h>
#include <math/geometry/3d/AimAngles.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/RigidMapping.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <optional>
#include <string>

using namespace aim_through_link;

namespace
{
// Degrees. `Elevation` is how far the opening's front faces up: 90 in a floor, 0 in a wall, -90 in a ceiling.
struct Facing
{
    float Elevation = 0.0f;
    float Yaw = 0.0f;
    float Roll = 0.0f;
};

ApertureFrame Opening(const Facing& facing)
{
    const Quatf rotation = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(facing.Yaw))
        * Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(facing.Elevation))
        * Quatf::FromAxisAngle(Vec3d::Forward(), ToRadians(facing.Roll));
    return MakeApertureFrame(Transform3f{ Vec3d::Zero(), rotation, Vec3d::One() }, { 1.0f, 1.0f });
}

struct Passage
{
    Passage(const Facing& in, const Facing& out)
        : Entry(Opening(in))
        , Exit(Opening(out))
        , LinkRotation(ApertureMapping(Entry, Exit).Rotation)
        , AimRotation(AimRotationThrough(LinkRotation, Entry.Normal, Vec3d::Up()))
        , Label(std::format("in facing {} up, yaw {}, roll {}; out facing {} up, yaw {}, roll {}", in.Elevation, in.Yaw,
                           in.Roll, out.Elevation, out.Yaw, out.Roll))
    {
    }

    ApertureFrame Entry;
    ApertureFrame Exit;
    Quatf LinkRotation;
    Quatf AimRotation;
    std::string Label;
};

Vec3d DirectionOf(const AimAngles& aim)
{
    return Quatf::FromPitchYawRoll(aim.Pitch, aim.Yaw, 0.0f).RotateVector(Vec3d::Forward());
}

constexpr float kYaws[] = { 0.0f, 37.0f, 90.0f, 180.0f, -123.0f };
constexpr float kSlopes[] = { -60.0f, -45.0f, -30.0f, 30.0f, 45.0f, 60.0f };
} // namespace

TEST(AimRotationThrough, IntoAWallEveryAimTurnsAlikeAndKeepsItsPitch)
{
    for (const float out : { 90.0f, -90.0f, 45.0f, -30.0f })
        for (const float yaw : kYaws)
        {
            const Passage passage({ .Elevation = 0.0f, .Yaw = 20.0f }, { .Elevation = out, .Yaw = yaw });
            std::optional<float> headingChange;
            for (const AimAngles& aim : AimsAround({ 20.0f, 200.0f }))
            {
                const TurnedAim turned = TurnAim(aim, passage.AimRotation);
                if (!headingChange)
                    headingChange = turned.YawChange;
                EXPECT_NEAR(YawBetween(turned.YawChange, *headingChange), 0.0f, 1e-5f) << passage.Label;
                EXPECT_EQ(turned.Aim.Pitch, aim.Pitch) << passage.Label;
                const AimAngles back = AimBeforeTurn(turned.Aim, passage.AimRotation);
                EXPECT_NEAR(back.Yaw, aim.Yaw, 1e-5f) << passage.Label;
                EXPECT_NEAR(back.Pitch, aim.Pitch, 1e-5f) << passage.Label;
            }
            EXPECT_NEAR(AngleBetween(passage.AimRotation, passage.LinkRotation), ToRadians(std::abs(out)), 1e-3f)
                << passage.Label;
        }
}

TEST(AimRotationThrough, IntoAFloorOrACeilingItIsTheWholeRotationToTheBit)
{
    for (const float in : { 90.0f, -90.0f })
        for (const float out : { 90.0f, -90.0f, 0.0f, 45.0f, -30.0f })
            for (const float inYaw : kYaws)
                for (const float outYaw : kYaws)
                {
                    const Passage passage({ .Elevation = in, .Yaw = inYaw }, { .Elevation = out, .Yaw = outYaw });
                    EXPECT_EQ(passage.AimRotation, passage.LinkRotation) << passage.Label;
                }
}

TEST(AimRotationThrough, ALinkThatKeepsUpIsTheWholeRotationToTheBit)
{
    for (const float inYaw : kYaws)
        for (const float outYaw : kYaws)
            for (const Passage& passage : { Passage({ .Yaw = inYaw }, { .Yaw = outYaw }),
                                            Passage({ .Elevation = 40.0f, .Yaw = inYaw },
                                                    { .Elevation = -40.0f, .Yaw = outYaw }) })
                EXPECT_EQ(passage.AimRotation, passage.LinkRotation) << passage.Label;
}

TEST(AimRotationThrough, AnySlopeTurnsBackExactly)
{
    for (const float in : kSlopes)
        for (const float out : { -90.0f, -60.0f, -45.0f, -30.0f, 0.0f, 30.0f, 45.0f, 60.0f, 90.0f })
            for (const float yaw : kYaws)
            {
                const Passage passage({ .Elevation = in }, { .Elevation = out, .Yaw = yaw });
                for (float aimYaw = -180.0f; aimYaw < 180.0f; aimYaw += 30.0f)
                    for (float pitch = -80.0f; pitch <= 80.0f; pitch += 10.0f)
                    {
                        const AimAngles aim{ ToRadians(aimYaw), ToRadians(pitch) };
                        const AimAngles again =
                            TurnAim(AimBeforeTurn(aim, passage.AimRotation), passage.AimRotation).Aim;
                        ASSERT_NEAR(again.Yaw, aim.Yaw, 2e-5f / std::cos(aim.Pitch)) << passage.Label;
                        ASSERT_NEAR(again.Pitch, aim.Pitch, 2e-5f) << passage.Label;
                    }
            }
}

TEST(AimRotationThrough, ASlopeTurningFromAFloorToACeilingChangesItWithoutAJump)
{
    constexpr float kStep = 0.25f;
    // Bounds the turn between the aim's rotations of two entries a step apart: the link's rotation turns by the
    // step, and the share of a tilt of at most half a turn that is taken out changes by at most sin 2e a radian.
    constexpr float kMost = (1.0f + std::numbers::pi_v<float>) * ToRadians(kStep) + 1e-3f;
    for (const float out : { -90.0f, -45.0f, 0.0f, 45.0f, 90.0f })
        for (const float yaw : { 0.0f, 37.0f, 180.0f })
        {
            std::optional<Quatf> last;
            for (float in = -90.0f; in <= 90.0f; in += kStep)
            {
                const Passage passage({ .Elevation = in }, { .Elevation = out, .Yaw = yaw });
                ASSERT_NEAR(passage.AimRotation.Length(), 1.0f, 1e-5f) << passage.Label;
                if (last)
                {
                    ASSERT_LT(AngleBetween(*last, passage.AimRotation), kMost) << passage.Label;
                }
                last = passage.AimRotation;
            }
        }
}

// The exit rolled half over, so the link carries up to straight down and no turn back is the shortest.
TEST(AimRotationThrough, AnOpeningThatTurnsTheWorldOverIsRightedAboutTheLineOut)
{
    for (const float yaw : kYaws)
    {
        const Passage walls({ .Yaw = 0.0f }, { .Yaw = yaw, .Roll = 180.0f });
        ASSERT_LT(walls.LinkRotation.RotateVector(Vec3d::Up()).Y, -0.9999f) << walls.Label;
        const AimAngles walkingIn{ std::numbers::pi_v<float>, 0.0f };
        const AimAngles out = TurnAim(walkingIn, walls.AimRotation).Aim;
        EXPECT_LT((DirectionOf(out) - walls.Exit.Normal).Magnitude(), 1e-4f) << walls.Label << ": looking out of it";
        EXPECT_NEAR(TurnAim({ 0.4f, 0.5f }, walls.AimRotation).Aim.Pitch, 0.5f, 1e-4f) << walls.Label;

        for (const float slope : kSlopes)
        {
            const Passage slopes({ .Elevation = slope }, { .Elevation = slope, .Yaw = yaw, .Roll = 180.0f });
            ASSERT_LT(slopes.LinkRotation.RotateVector(Vec3d::Up()).Y, -0.9999f) << slopes.Label;
            EXPECT_NEAR(slopes.AimRotation.Length(), 1.0f, 1e-5f) << slopes.Label;
            const AimAngles level = TurnAim(walkingIn, slopes.AimRotation).Aim;
            EXPECT_NEAR(level.Pitch, 0.0f, 1e-3f) << slopes.Label;
            const Vec3d outwards{ slopes.Exit.Normal.X, 0.0f, slopes.Exit.Normal.Z };
            EXPECT_LT((DirectionOf(level) - outwards.Normalized()).Magnitude(), 1e-3f) << slopes.Label;
        }
    }
}

// The tolerance for lying flat is KeepsUp's, about 0.26 degrees.
TEST(AimRotationThrough, AnEntryAHairOffFlatIsTheWholeRotationToTheBit)
{
    for (const float lean : { 0.2f, -0.2f })
        for (const float yaw : kYaws)
        {
            const Passage passage({ .Elevation = 90.0f - lean }, { .Elevation = 90.0f, .Yaw = yaw });
            ASSERT_LT(passage.LinkRotation.RotateVector(Vec3d::Up()).Y, -0.99999f) << passage.Label;
            EXPECT_EQ(passage.AimRotation, passage.LinkRotation) << passage.Label;
        }
}

// Walking in level: the way the walker looks once out, in the plane it walks in.
Vec3d WalkedOutLooking(const Passage& passage)
{
    const AimAngles walkingIn{ YawOfDirection(-passage.Entry.Normal), 0.0f };
    return DirectionOf({ TurnAim(walkingIn, passage.AimRotation).Aim.Yaw, 0.0f });
}

// More than zero looking away from the exit, less looking at it.
float AwayFromTheExit(const Passage& passage)
{
    return WalkedOutLooking(passage).Dot(passage.Exit.Normal);
}

// The lean from flat of an exit whose way out is not settled once it is also rolled half round
// (docs/gameplay/relocation.md, "Where the rule has a seam").
constexpr float kSeamLean = 12.71f;

// Radians between the exit and the nearest of the two that have no way out, both turned the other way up.
float ToTheSeam(const ApertureFrame& exit)
{
    const Vec3d upInTheExit{ exit.Right.Y, exit.Up.Y, exit.Normal.Y };
    const float lean = ToRadians(kSeamLean);
    const auto to = [&](float side) {
        return std::acos(std::clamp(upInTheExit.Dot(Vec3d{ 0.0f, -std::sin(lean), side * std::cos(lean) }), -1.0f, 1.0f));
    };
    return std::min(to(1.0f), to(-1.0f));
}

TEST(AimRotationThrough, AWalkerIntoAWallLooksAwayFromAnExitThatLeansAndIsRolledFarOver)
{
    for (const float yaw : kYaws)
        for (const Facing& exit : { Facing{ 10.0f, yaw, 170.0f }, Facing{ 10.0f, yaw, 175.0f }, Facing{ 10.0f, yaw, 180.0f },
                                    Facing{ 45.0f, yaw, 135.0f }, Facing{ 45.0f, yaw, 160.0f }, Facing{ 45.0f, yaw, 180.0f },
                                    Facing{ -45.0f, yaw, 200.0f }, Facing{ 60.0f, yaw, 180.0f } })
        {
            const Passage passage({}, exit);
            EXPECT_GT(AwayFromTheExit(passage), 0.45f) << passage.Label;
        }
}

TEST(AimRotationThrough, AnEntryALittleOffLevelAndAnExitUpsideDownIsWalkedOutOfLikeALevelOne)
{
    for (const float yaw : kYaws)
        for (const float lean : { 0.2f, -0.2f, 0.3f, -0.3f, 2.0f, -2.0f })
        {
            const Passage passage({ .Elevation = lean }, { .Yaw = yaw, .Roll = 180.0f });
            EXPECT_GT(AwayFromTheExit(passage), 0.999f) << passage.Label;
        }
}

TEST(AimRotationThrough, HoweverAnExitIsRolledAWalkerLooksAwayFromItUnlessItLiesNearlyFlat)
{
    for (float elevation = -89.0f; elevation <= 89.0f; elevation += 1.0f)
        for (float roll = 0.0f; roll < 360.0f; roll += 3.0f)
        {
            const Passage passage({}, { elevation, 37.0f, roll });
            const float leanFromFlat = 90.0f - std::abs(elevation);
            const float away = AwayFromTheExit(passage);
            if (leanFromFlat > kSeamLean)
                ASSERT_GT(away, 0.0f) << passage.Label;
            else
                ASSERT_GT(away, -std::sin(ToRadians(kSeamLean))) << passage.Label;
        }
}

TEST(AimRotationThrough, LeaningOrRollingAnExitALittleTurnsAWalkerALittle)
{
    constexpr float kStep = 1.0f;
    const float clearOfTheSeam = ToRadians(10.0f);
    // A step of the exit's angle moves it over a circle around the seam, so turns the way out by at most
    // the step over the sine of how far off the seam is.
    const float most = ToRadians(kStep) / std::sin(clearOfTheSeam) + 1e-3f;
    int compared = 0;
    for (float elevation = -90.0f; elevation < 90.0f; elevation += kStep)
        for (float roll = 0.0f; roll < 360.0f; roll += kStep)
        {
            const Passage here({}, { elevation, 37.0f, roll });
            if (ToTheSeam(here.Exit) < clearOfTheSeam)
                continue;
            for (const Passage& beside : { Passage({}, { elevation + kStep, 37.0f, roll }),
                                           Passage({}, { elevation, 37.0f, roll + kStep }) })
            {
                ++compared;
                ASSERT_LT(AngleBetween(here.AimRotation, beside.AimRotation), most) << here.Label << "\n" << beside.Label;
            }
        }
    EXPECT_GT(compared, 100000);
}

// A level floor is where most rolled exits lie: a stray degree of lean, whichever way, must not turn anyone round.
TEST(AimRotationThrough, AFloorOrCeilingExitALittleOffFlatIsWalkedOutOfLikeAFlatOne)
{
    for (const float flat : { 90.0f, -90.0f })
        for (float roll = 0.0f; roll < 360.0f; roll += 15.0f)
        {
            const Vec3d level = WalkedOutLooking(Passage({}, { flat, 37.0f, roll }));
            const Vec3d leaning = WalkedOutLooking(Passage({}, { flat - std::copysign(1.0f, flat), 37.0f, roll }));
            EXPECT_GT(level.Dot(leaning), std::cos(ToRadians(6.0f))) << flat << " rolled " << roll;
        }
}

// What is left of the tilt can come out either way round, so the exact half turn, which is what a level is
// authored with, is kept clear of where the two meet.
TEST(AimRotationThrough, OutOfASlopeAnExitRolledHalfRoundIsSettledOneWay)
{
    for (const float in : { -45.0f, -20.0f, 20.0f, 45.0f })
        for (const float out : { -60.0f, -30.0f, 0.0f, 30.0f, 60.0f })
            for (const float yaw : kYaws)
            {
                const Passage passage({ .Elevation = in }, { out, yaw, 180.0f });
                EXPECT_GT(AwayFromTheExit(passage), 0.0f) << passage.Label;
                for (const float off : { -0.02f, 0.02f })
                    EXPECT_LT(AngleBetween(passage.AimRotation,
                                           Passage({ .Elevation = in }, { out, yaw, 180.0f + off }).AimRotation),
                              ToRadians(0.2f))
                        << passage.Label << ", " << off << " further";
            }
}

TEST(AimRotationThrough, AtTheSeamItIsStillATurnAboutUp)
{
    for (const float side : { 1.0f, -1.0f })
        for (const float off : { -0.01f, 0.0f, 0.01f })
        {
            const Passage passage({}, { side * (90.0f - kSeamLean + off), 37.0f, 180.0f });
            EXPECT_NEAR(passage.AimRotation.Length(), 1.0f, 1e-5f) << passage.Label;
            EXPECT_TRUE(KeepsWorldUp(passage.AimRotation)) << passage.Label;
        }
}

// Degrees from the way the exit leans, level, to the way a walker out of it looks.
float OffDownhill(const Passage& passage)
{
    return ToDegrees(std::abs(YawBetween(YawOfDirection(WalkedOutLooking(passage)), YawOfDirection(passage.Exit.Normal))));
}

// 15 degrees is the step Kyusu's rotate handle snaps to, so a ramp designers get by dragging: a seam moved past it
// would bring people out of these looking uphill.
TEST(AimRotationThrough, AnExitUpsideDownOnAFifteenDegreeRampIsWalkedOutOfDownhill)
{
    for (const float elevation : { 75.0f, -75.0f })
        for (const float yaw : kYaws)
        {
            const Passage passage({}, { elevation, yaw, 180.0f });
            EXPECT_LT(OffDownhill(passage), 0.1f) << passage.Label;
        }
}

// The value is worked out apart from the engine, from the formula in docs/gameplay/relocation.md.
TEST(AimRotationThrough, AnExitRolledPartWayOnAGentleRampIsWalkedOutOfBetweenItsLeanAndItsUp)
{
    for (const float yaw : kYaws)
    {
        const Passage passage({}, { 87.0f, yaw, 100.0f });
        EXPECT_NEAR(OffDownhill(passage), 86.26f, 0.05f) << passage.Label;
    }
}

TEST(AimRotationThrough, OutOfARolledExitAnAimTurnsBackExactly)
{
    for (const float in : { 0.0f, 30.0f, -50.0f })
        for (const Facing& out : { Facing{ 0.0f, 37.0f, 70.0f }, Facing{ 45.0f, 37.0f, 150.0f }, Facing{ -30.0f, 90.0f, 180.0f },
                                   Facing{ 80.0f, -123.0f, 100.0f } })
        {
            const Passage passage({ .Elevation = in }, out);
            for (const AimAngles& aim : AimsAround({ 0.0f, 90.0f, 180.0f, 270.0f }))
            {
                const AimAngles again = TurnAim(AimBeforeTurn(aim, passage.AimRotation), passage.AimRotation).Aim;
                ASSERT_NEAR(again.Yaw, aim.Yaw, 2e-5f / std::cos(aim.Pitch)) << passage.Label;
                ASSERT_NEAR(again.Pitch, aim.Pitch, 2e-5f) << passage.Label;
            }
        }
}

TEST(AimRotationThrough, ThereAndBackBetweenRolledWallsIsNoTurn)
{
    for (const float yaw : kYaws)
        for (const float in : { 0.0f, 30.0f, 170.0f })
            for (const float out : { 0.0f, 90.0f, 135.0f, 180.0f, 260.0f })
            {
                const Facing room{ .Yaw = 20.0f, .Roll = in };
                const Facing hall{ .Yaw = yaw, .Roll = out };
                const Passage there(room, hall);
                const Passage back(hall, room);
                EXPECT_LT(AngleBetween(back.AimRotation * there.AimRotation, Quatf::Identity()), ToRadians(0.002f))
                    << there.Label;
            }
}

// Either side of the roll that counts as none, a sine of 1e-4, the two ways of working the turn out agree.
TEST(AimRotationThrough, WhereAnExitStartsToCountAsRolledNothingJumps)
{
    const auto degreesOf = [](float sine) { return ToDegrees(std::asin(sine)); };
    constexpr float kUnder = 0.5e-4f;
    constexpr float kOver = 2.0e-4f;
    for (const float in : { 0.0f, 40.0f })
    {
        for (const float elevation : { -45.0f, 10.0f, 45.0f, 80.0f })
        {
            const float level = std::cos(ToRadians(elevation));
            const Passage under({ .Elevation = in }, { elevation, 37.0f, degreesOf(kUnder / level) });
            const Passage over({ .Elevation = in }, { elevation, 37.0f, degreesOf(kOver / level) });
            EXPECT_LT(AngleBetween(under.AimRotation, over.AimRotation), 1e-3f) << over.Label;
        }
        const Passage under({ .Elevation = in }, { 90.0f - degreesOf(kUnder), 37.0f, 90.0f });
        const Passage over({ .Elevation = in }, { 90.0f - degreesOf(kOver), 37.0f, 90.0f });
        EXPECT_LT(AngleBetween(under.AimRotation, over.AimRotation), 1e-3f) << over.Label;
    }
}

TEST(AimRotationThrough, ForAnUpThatIsNotTheWorldsTheWholeRuleTurnsWithIt)
{
    const Quatf tipped = Quatf::FromAxisAngle(Vec3d(1.0f, 2.0f, -0.5f).Normalized(), ToRadians(110.0f));
    const Vec3d up = tipped.RotateVector(Vec3d::Up());
    for (const float in : { 0.0f, 35.0f })
        for (const Facing& out : { Facing{ 0.0f, 37.0f, 0.0f }, Facing{ 90.0f, 37.0f, 0.0f }, Facing{ 45.0f, 37.0f, 150.0f },
                                   Facing{ -75.0f, 90.0f, 180.0f } })
        {
            const Passage passage({ .Elevation = in }, out);
            const Quatf about = AimRotationThrough(tipped * passage.LinkRotation * tipped.Conjugate(),
                                                   tipped.RotateVector(passage.Entry.Normal), up);
            EXPECT_LT(AngleBetween(about, tipped * passage.AimRotation * tipped.Conjugate()), 1e-3f) << passage.Label;
        }
}
