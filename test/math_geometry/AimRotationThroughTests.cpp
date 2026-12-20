// What turns an aim through an opening, by how upright the opening it enters stands
// (docs/gameplay/relocation.md, "Aim").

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
#include <vector>

namespace
{
constexpr float kWholeTurn = 2.0f * std::numbers::pi_v<float>;

// `elevation` degrees is how far the opening's front faces up: 90 in a floor, 0 in a wall, -90 in a ceiling.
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
        , Whole(ApertureMapping(Entry, Exit).Rotation)
        , ForAim(AimRotationThrough(Whole, Entry.Normal, Vec3d::Up()))
        , What(std::format("in facing {} up, yaw {}, roll {}; out facing {} up, yaw {}, roll {}", in.Elevation, in.Yaw,
                           in.Roll, out.Elevation, out.Yaw, out.Roll))
    {
    }

    ApertureFrame Entry;
    ApertureFrame Exit;
    Quatf Whole;
    Quatf ForAim;
    std::string What;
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
            const Passage passage({ 0.0f, 20.0f }, { out, yaw });
            std::optional<float> headingChange;
            for (const float facing : { 20.0f, 200.0f })
                for (const float side : { -30.0f, -15.0f, 0.0f, 15.0f, 30.0f })
                    for (float pitch = -60.0f; pitch <= 60.0f; pitch += 10.0f)
                    {
                        const AimAngles aim{ ToRadians(facing + side), ToRadians(pitch) };
                        const TurnedAim turned = TurnAim(aim, passage.ForAim);
                        if (!headingChange)
                            headingChange = turned.YawChange;
                        EXPECT_NEAR(std::remainder(turned.YawChange - *headingChange, kWholeTurn), 0.0f, 1e-5f)
                            << passage.What;
                        EXPECT_EQ(turned.Aim.Pitch, aim.Pitch) << passage.What;
                        const AimAngles back = AimBeforeTurn(turned.Aim, passage.ForAim);
                        EXPECT_NEAR(back.Yaw, aim.Yaw, 1e-5f) << passage.What;
                        EXPECT_NEAR(back.Pitch, aim.Pitch, 1e-5f) << passage.What;
                    }
            EXPECT_NEAR(AngleBetween(passage.ForAim, passage.Whole), ToRadians(std::abs(out)), 1e-3f) << passage.What;
        }
}

TEST(AimRotationThrough, IntoAFloorOrACeilingItIsTheWholeRotationToTheBit)
{
    for (const float in : { 90.0f, -90.0f })
        for (const float out : { 90.0f, -90.0f, 0.0f, 45.0f, -30.0f })
            for (const float inYaw : kYaws)
                for (const float outYaw : kYaws)
                {
                    const Passage passage({ in, inYaw }, { out, outYaw });
                    EXPECT_EQ(passage.ForAim, passage.Whole) << passage.What;
                }
}

TEST(AimRotationThrough, WhatKeepsUpIsTheWholeRotationToTheBit)
{
    for (const float inYaw : kYaws)
        for (const float outYaw : kYaws)
            for (const Passage& passage : { Passage({ 0.0f, inYaw }, { 0.0f, outYaw }),
                                            Passage({ 40.0f, inYaw }, { -40.0f, outYaw }) })
                EXPECT_EQ(passage.ForAim, passage.Whole) << passage.What;
}

TEST(AimRotationThrough, AnySlopeTurnsBackExactly)
{
    for (const float in : kSlopes)
        for (const float out : { -90.0f, -60.0f, -45.0f, -30.0f, 0.0f, 30.0f, 45.0f, 60.0f, 90.0f })
            for (const float yaw : kYaws)
            {
                const Passage passage({ in, 0.0f }, { out, yaw });
                for (float aimYaw = -180.0f; aimYaw < 180.0f; aimYaw += 30.0f)
                    for (float pitch = -80.0f; pitch <= 80.0f; pitch += 10.0f)
                    {
                        const AimAngles aim{ ToRadians(aimYaw), ToRadians(pitch) };
                        const AimAngles again = TurnAim(AimBeforeTurn(aim, passage.ForAim), passage.ForAim).Aim;
                        ASSERT_NEAR(again.Yaw, aim.Yaw, 2e-5f / std::cos(aim.Pitch)) << passage.What;
                        ASSERT_NEAR(again.Pitch, aim.Pitch, 2e-5f) << passage.What;
                    }
            }
}

TEST(AimRotationThrough, ASlopeTurningFromAFloorToACeilingChangesItWithoutAJump)
{
    constexpr float kStep = 0.25f;
    // The whole rotation turns with the entry, and the share taken out by at most a half turn times sin 2e.
    constexpr float kMost = (1.0f + std::numbers::pi_v<float>) * ToRadians(kStep) + 1e-3f;
    for (const float out : { -90.0f, -45.0f, 0.0f, 45.0f, 90.0f })
        for (const float yaw : { 0.0f, 37.0f, 180.0f })
        {
            std::optional<Quatf> last;
            for (float in = -90.0f; in <= 90.0f; in += kStep)
            {
                const Passage passage({ in, 0.0f }, { out, yaw });
                ASSERT_NEAR(passage.ForAim.Length(), 1.0f, 1e-5f) << passage.What;
                if (last)
                {
                    ASSERT_LT(AngleBetween(*last, passage.ForAim), kMost) << passage.What;
                }
                last = passage.ForAim;
            }
        }
}

// The exit rolled half over, so the link carries up to straight down and no turn back is the shortest.
TEST(AimRotationThrough, AnOpeningThatTurnsTheWorldOverIsRightedAboutTheLineOut)
{
    for (const float yaw : kYaws)
    {
        const Passage walls({ 0.0f, 0.0f }, { 0.0f, yaw, 180.0f });
        ASSERT_LT(walls.Whole.RotateVector(Vec3d::Up()).Y, -0.9999f) << walls.What;
        const AimAngles walkingIn{ std::numbers::pi_v<float>, 0.0f };
        const AimAngles out = TurnAim(walkingIn, walls.ForAim).Aim;
        EXPECT_LT((DirectionOf(out) - walls.Exit.Normal).Magnitude(), 1e-4f) << walls.What << ": looking out of it";
        EXPECT_NEAR(TurnAim({ 0.4f, 0.5f }, walls.ForAim).Aim.Pitch, 0.5f, 1e-4f) << walls.What;

        for (const float slope : kSlopes)
        {
            const Passage slopes({ slope, 0.0f }, { slope, yaw, 180.0f });
            ASSERT_LT(slopes.Whole.RotateVector(Vec3d::Up()).Y, -0.9999f) << slopes.What;
            EXPECT_NEAR(slopes.ForAim.Length(), 1.0f, 1e-5f) << slopes.What;
            const Passage again({ slope, 0.0f }, { slope, yaw, 180.0f });
            EXPECT_EQ(slopes.ForAim, again.ForAim) << slopes.What;
            const AimAngles level = TurnAim(walkingIn, slopes.ForAim).Aim;
            EXPECT_NEAR(level.Pitch, 0.0f, 1e-3f) << slopes.What;
            const Vec3d outwards{ slopes.Exit.Normal.X, 0.0f, slopes.Exit.Normal.Z };
            EXPECT_LT((DirectionOf(level) - outwards.Normalized()).Magnitude(), 1e-3f) << slopes.What;
        }
    }
}
