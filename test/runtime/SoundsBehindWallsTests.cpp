// What is in the way of a sound muffles it, from its first moment and as the listener moves.

#include "../support/AcousticBaking.h"
#include "SoundTestContent.h"

#include <spatial/acoustic/ZoneAcoustics.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <vector>

using namespace WalledRooms;

namespace
{
constexpr std::string_view kAcrossTheHouse = R"(, "falloff": { "inner": 1, "outer": 60 })";
constexpr ZoneId kHouse{ 1 };
constexpr Vec3d kInWest(3.0f, 1.6f, 1.0f);
constexpr Vec3d kInEast(9.0f, 1.6f, 1.0f);
constexpr Vec3d kAlsoInEast(10.0f, 1.6f, 3.0f);
constexpr double kLongEnough = 2.0;

class SoundsBehindWalls : public ::testing::Test
{
protected:
    void SetUp() override
    {
        if (!Scene.Sounds.CanPlay())
            GTEST_SKIP() << "no audio backend";
    }

    void Build(const Level& level)
    {
        AcousticZones& zones = Scene.Entities.AddResource<AcousticZones>();
        zones.Put(kHouse, { .Zone = Bake(level).Zone, .SurfaceTags = {}, .Ways = {}, .Joins = {} }, {});
    }

    VoiceId Hum(const Vec3d& at)
    {
        return Scene.Sounds.Play(Scene.Entities, Hums, { .Looping = true, .Point = at });
    }

    float LowPassOf(VoiceId voice) const { return Scene.Audio.GetLowPassHz(voice); }

    static EngineAudioConfig RingingBus()
    {
        EngineAudioConfig config = SoundTestContent::Bus("Sfx", 64);
        config.Buses.front().Rings = true;
        return config;
    }

    SoundWorld Scene{ RingingBus() };
    DataAssetHandle Hums = Scene.AddTone("hum", kAcrossTheHouse);
};
} // namespace

TEST_F(SoundsBehindWalls, OneInTheNextRoomStartsMuffledAndOneInThisRoomDoesNot)
{
    Build(TwoRooms(std::array{ kDoor }));
    Scene.Frame(kInWest);
    const VoiceId here = Hum(kInWest + Vec3d(1.0f, 0.0f, 0.0f));
    const VoiceId nextDoor = Hum(kInEast);
    EXPECT_FLOAT_EQ(LowPassOf(here), kUnfilteredHz);
    EXPECT_LT(LowPassOf(nextDoor), 8000.0f);
    EXPECT_TRUE(Scene.Sounds.IsInReach(nextDoor));
}

TEST_F(SoundsBehindWalls, SteppingBehindAWallMufflesOverAMoment)
{
    Build(TwoRooms(std::array{ kDoor }));
    Scene.Frame(kAlsoInEast);
    const VoiceId voice = Hum(kInEast);
    ASSERT_FLOAT_EQ(LowPassOf(voice), kUnfilteredHz);

    Scene.Frame(kInWest);
    const float atOnce = LowPassOf(voice);
    Scene.Frame(kInWest, kLongEnough);
    const float settled = LowPassOf(voice);
    EXPECT_GT(atOnce, settled + 500.0f);
    Scene.Frame(kAlsoInEast, kLongEnough);
    EXPECT_FLOAT_EQ(LowPassOf(voice), kUnfilteredHz) << "and it clears again";
}

TEST_F(SoundsBehindWalls, OneShutInAThickBunkerIsOutOfReach)
{
    Level bunker;
    AddShell(bunker, { 14.0f, kHeight, kRoom });
    AddWallWithHoles(bunker, kRoom, 3.0f, {});
    Build(bunker);
    Scene.Frame(kInWest);
    const VoiceId voice = Hum({ 11.0f, 1.6f, 1.0f });
    ASSERT_TRUE(voice.IsValid());
    EXPECT_FALSE(Scene.Sounds.IsInReach(voice)) << "so it gives way first, and has no caption";
}

TEST_F(SoundsBehindWalls, WithMoreThanAreAskedEachFrameTheRestAreAskedNext)
{
    Build(TwoRooms(std::array{ kDoor }));
    Scene.Frame(kAlsoInEast);
    std::vector<VoiceId> voices;
    for (std::size_t sound = 0; sound < SoundPlayer::kMostAskedAgain * 2; ++sound)
        voices.push_back(Hum(kInEast));
    const auto muffled = [&] {
        return static_cast<std::size_t>(
            std::ranges::count_if(voices, [&](VoiceId voice) { return LowPassOf(voice) < 19000.0f; }));
    };
    ASSERT_EQ(muffled(), 0u);
    Scene.Frame(kInWest);
    EXPECT_EQ(muffled(), SoundPlayer::kMostAskedAgain);
    Scene.Frame(kInWest);
    EXPECT_EQ(muffled(), voices.size());
}

TEST_F(SoundsBehindWalls, OnceItsZoneHasGoneNothingIsInTheWay)
{
    Build(TwoRooms(std::array{ kDoor }));
    Scene.Frame(kInWest);
    const VoiceId voice = Hum(kInEast);
    ASSERT_LT(LowPassOf(voice), 8000.0f);
    Scene.Entities.GetResource<AcousticZones>().Remove(kHouse);
    Scene.Frame(kInWest, kLongEnough);
    EXPECT_GT(LowPassOf(voice), 19000.0f);
}

TEST_F(SoundsBehindWalls, TheRoomRoundTheListenerRingsAndOutOfItNothingDoes)
{
    Build(TwoRooms(std::array{ kDoor }));
    Scene.Frame(kInWest);
    EXPECT_GT(Scene.Audio.GetRoom().RingLevel, 0.0f);
    EXPECT_GT(Scene.Audio.GetRoom().RingSeconds, 0.3f);
    Scene.Frame(kInWest + Vec3d(0.0f, 500.0f, 0.0f));
    EXPECT_EQ(Scene.Audio.GetRoom().RingLevel, 0.0f);
}
