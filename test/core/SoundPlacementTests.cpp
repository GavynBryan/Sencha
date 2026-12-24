// Which side a sound is heard on, and how loud, follow where the listener stands and faces.

#include "../../engine/src/audio/SoundPlacement.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <numbers>

namespace
{
constexpr DistanceFalloff kFar{ .Inner = 1.0f, .Outer = 10000.0f };

float PanAt(const Transform3f& listener, const Vec3d& position)
{
    return PlaceSound(listener, position, kFar).Pan;
}
} // namespace

TEST(SoundPlacement, SidesFollowTheListener)
{
    Transform3f listener = Transform3f::Identity();
    listener.Position = Vec3d(100.0f, 2.0f, -50.0f);
    const Vec3d eastOf = listener.Position + Vec3d(10.0f, 0.0f, 0.0f);
    EXPECT_GT(PanAt(listener, eastOf), 0.7f);
    EXPECT_LT(PanAt(listener, listener.Position - Vec3d(10.0f, 0.0f, 0.0f)), -0.7f);

    listener.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float>);
    EXPECT_LT(PanAt(listener, eastOf), -0.7f) << "turned round, it is on the other side";
}

TEST(SoundPlacement, AheadBehindAndOverheadAreInTheMiddle)
{
    for (const Vec3d& offset : { Vec3d(0, 0, -5), Vec3d(0, 0, 5), Vec3d(0, 5, 0), Vec3d(0, 0, 0) })
        EXPECT_NEAR(PanAt(Transform3f::Identity(), offset), 0.0f, 1e-6f);
}

TEST(SoundPlacement, NoSoundLeavesAnEarSilent)
{
    EXPECT_LT(PanAt(Transform3f::Identity(), Vec3d(5000, 0, 0)), 0.9f);
}

TEST(SoundPlacement, WalkingThroughASoundDoesNotJumpSides)
{
    const Transform3f listener = Transform3f::Identity();
    float previous = PanAt(listener, Vec3d(-2.0f, 0, 0));
    for (float x = -2.0f; x <= 2.0f; x += 0.05f)
    {
        const float pan = PanAt(listener, Vec3d(x, 0, 0));
        EXPECT_LT(std::abs(pan - previous), 0.06f) << x;
        previous = pan;
    }
}

TEST(SoundPlacement, LoudnessFallsFromFullToNothing)
{
    const auto gainAt = [](float metres) {
        return PlaceSound(Transform3f::Identity(), Vec3d(0, 0, -metres), { .Inner = 2.0f, .Outer = 10.0f }).Gain;
    };
    EXPECT_FLOAT_EQ(gainAt(0.0f), 1.0f);
    EXPECT_FLOAT_EQ(gainAt(2.0f), 1.0f);
    EXPECT_FLOAT_EQ(gainAt(6.0f), 0.25f) << "half way, a quarter";
    EXPECT_FLOAT_EQ(gainAt(10.0f), 0.0f);
    EXPECT_FLOAT_EQ(gainAt(500.0f), 0.0f);
}

namespace
{
AcousticArrival Arriving(AcousticArrivalKind kind, float metres, const AcousticLoss& loss, const Vec3d& from)
{
    return { .Kind = kind, .Route = { .Metres = metres, .Loss = loss, .FirstPoint = from, .LastPoint = {} } };
}
} // namespace

TEST(SoundPlacement, NothingInTheWayChangesNothing)
{
    const Vec3d position(6.0f, 0.0f, -8.0f);
    const std::array arrivals{ Arriving(AcousticArrivalKind::Direct, 10.0f, {}, position) };
    const SoundObstruction none = ObstructionOf(arrivals, Vec3d::Zero(), kFar);
    EXPECT_FLOAT_EQ(none.GainShare, 1.0f);
    EXPECT_FLOAT_EQ(none.HighShare, 1.0f);
    EXPECT_NEAR(none.Astray.Magnitude(), 0.0f, 1e-6f);
}

TEST(SoundPlacement, RoundACornerItIsQuieterDullerAndComesFromTheOpening)
{
    const Vec3d position(8.0f, 0.0f, -6.0f);
    const Vec3d opening(-3.0f, 0.0f, -4.0f);
    const std::array arrivals{
        Arriving(AcousticArrivalKind::Through, 10.0f, { .Decibels = 40.0f, .HighDecibels = 60.0f }, position),
        Arriving(AcousticArrivalKind::Around, 16.0f, { .Decibels = 6.0f, .HighDecibels = 18.0f }, opening)
    };
    const Transform3f listener = Transform3f::Identity();
    const SoundPlacement clear = PlaceSound(listener, position, kFar);
    const SoundPlacement round = PlaceSound(listener, position, kFar, ObstructionOf(arrivals, Vec3d::Zero(), kFar));
    EXPECT_GT(clear.Pan, 0.5f);
    EXPECT_LT(round.Pan, -0.4f);
    EXPECT_NEAR(round.Gain / clear.Gain, 0.5f, 0.02f) << "6 dB";
    EXPECT_FLOAT_EQ(clear.LowPassHz, kUnfilteredHz);
    EXPECT_NEAR(round.LowPassHz, 2030.0f, 40.0f) << "12 dB down at 4000 Hz is an octave below it, and a little more";
}

TEST(SoundPlacement, OneNearerThanItStandsFadesByHowNearItIs)
{
    const Vec3d position(0.0f, 0.0f, -500.0f);
    const std::array arrivals{ Arriving(AcousticArrivalKind::Through, 500.0f, { .Decibels = 90.0f }, position),
                               Arriving(AcousticArrivalKind::Around, 4.0f, {}, { 0.0f, 0.0f, 2.0f }) };
    const SoundObstruction nearer = ObstructionOf(arrivals, Vec3d::Zero(), kFar);
    EXPECT_FLOAT_EQ(nearer.MetresNearer, 496.0f);
    const auto gainOf = [&](const Vec3d& at, const SoundObstruction& obstruction)
    { return PlaceSound(Transform3f::Identity(), at, kFar, obstruction).Gain; };
    EXPECT_NEAR(gainOf(position, nearer), gainOf({ 0.0f, 0.0f, -4.0f }, {}), 0.01f);
    EXPECT_FLOAT_EQ(SoundObstruction{}.BlendedWith(nearer, 0.25f).MetresNearer, 124.0f) << "followed like the rest";
}

TEST(SoundPlacement, BeyondItsFalloffTheLongWayRoundIsNotHeard)
{
    constexpr DistanceFalloff kNear{ .Inner = 1.0f, .Outer = 12.0f };
    const Vec3d position(0.0f, 0.0f, -10.0f);
    const std::array arrivals{
        Arriving(AcousticArrivalKind::Through, 10.0f, { .Decibels = 70.0f, .HighDecibels = 99.0f }, position),
        Arriving(AcousticArrivalKind::Around, 16.0f, {}, position)
    };
    EXPECT_EQ(PlaceSound(Transform3f::Identity(), position, kNear, ObstructionOf(arrivals, Vec3d::Zero(), kNear)).Gain,
              0.0f)
        << "and 70 dB down is as good as silent";
}

TEST(SoundPlacement, TheRoomGoesOnHearingASoundTooFarOffToHearByItself)
{
    const auto at = [](float metres, const SoundObstruction& obstruction = {}) {
        return PlaceSound(Transform3f::Identity(), Vec3d(0, 0, -metres), { .Inner = 1.0f, .Outer = 101.0f }, obstruction);
    };
    EXPECT_FLOAT_EQ(at(1.0f).RoomShare, 1.0f);
    EXPECT_GT(at(51.0f).RoomShare, at(51.0f).Gain);
    const SoundPlacement faint = at(100.0f);
    EXPECT_EQ(faint.Gain, 0.0f);
    EXPECT_GT(faint.RoomShare, 0.005f);
    EXPECT_EQ(at(101.0f).RoomShare, 0.0f);
    EXPECT_FLOAT_EQ(at(1.0f, { .GainShare = 0.1f, .HighShare = 0.1f }).RoomShare, 0.1f) << "a wall is in the way of both";
}
