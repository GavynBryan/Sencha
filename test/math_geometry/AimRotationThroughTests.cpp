// What turns an aim through an opening, by how upright the opening it enters stands
// (docs/gameplay/relocation.md, "Aim").

#include "../support/AimThroughLink.h"

#include <gtest/gtest.h>
#include <math/Angle.h>
#include <math/geometry/3d/AimAngles.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/RigidMapping.h>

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

float AngleBetween(const Quatf& a, const Quatf& b)
{
    const Quatf between = a.Conjugate() * b;
    return 2.0f * std::atan2(Vec3d(between.X, between.Y, between.Z).Magnitude(), std::abs(between.W));
}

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

// The exit faces straight up, so it has no level line to right the tilt about.
TEST(AimRotationThrough, AnExitFacingAlongUpHasNoLineOutAndKeepsTheWholeRotation)
{
    for (const float lean : { 0.2f, -0.2f })
        for (const float yaw : kYaws)
        {
            const Passage passage({ .Elevation = 90.0f - lean }, { .Elevation = 90.0f, .Yaw = yaw });
            ASSERT_LT(passage.LinkRotation.RotateVector(Vec3d::Up()).Y, -0.99999f) << passage.Label;
            EXPECT_EQ(passage.AimRotation, passage.LinkRotation) << passage.Label;
        }
}

// docs/deferred.md, "An exit hung upside down on a slope". A lean of 0.2 degrees is inside the window, 0.3 outside.
TEST(AimRotationThrough, TheUpsideDownWindowIsTwoSidedAndAWalkerPastItComesOutFacingTheExit)
{
    const AimAngles walkingIn{ std::numbers::pi_v<float>, 0.0f };
    for (const float yaw : kYaws)
        for (const float lean : { 0.2f, -0.2f, 0.3f, -0.3f })
        {
            const Passage passage({ .Elevation = lean }, { .Yaw = yaw, .Roll = 180.0f });
            const float alongExit = DirectionOf(TurnAim(walkingIn, passage.AimRotation).Aim).Dot(passage.Exit.Normal);
            if (std::abs(lean) < 0.25f)
                EXPECT_GT(alongExit, 0.99f) << passage.Label << ": looking out of it";
            else
                EXPECT_LT(alongExit, -0.99f) << passage.Label << ": looking at it";
        }
}
