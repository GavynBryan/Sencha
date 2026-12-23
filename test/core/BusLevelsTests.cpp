// Buses form a tree: what is done to one is done to everything under it.

#include "../../engine/src/audio/BusLevels.h"

#include <gtest/gtest.h>

#include <limits>

namespace
{
std::vector<BusLevel> LevelsOf(const std::vector<AudioBus>& buses, float masterGain = 1.0f)
{
    std::vector<BusLevel> levels;
    ComputeBusLevels(buses, masterGain, levels);
    return levels;
}

// World at half, Steps under it at half, Music beside them.
std::vector<AudioBus> Tree()
{
    return { { .Name = "World", .Volume = 0.5f, .LowPassHz = 2000.0f },
             { .Name = "Steps", .Volume = 0.5f, .Parent = 0u, .LowPassHz = 5000.0f },
             { .Name = "Music" } };
}
} // namespace

TEST(BusLevels, VolumesMultiplyAndTheLowestLowPassWins)
{
    std::vector<AudioBus> buses = Tree();
    buses[1].PlayerVolume = 0.5f;
    const std::vector<BusLevel> levels = LevelsOf(buses, 0.5f);
    EXPECT_FLOAT_EQ(levels[0].Gain, 0.25f);
    EXPECT_FLOAT_EQ(levels[1].Gain, 0.0625f);
    EXPECT_FLOAT_EQ(levels[1].LowPassHz, 2000.0f) << "nothing under a muffled bus is clearer than it";
    EXPECT_FLOAT_EQ(levels[2].Gain, 0.5f);
    EXPECT_FLOAT_EQ(levels[2].LowPassHz, kUnfilteredHz);
}

TEST(BusLevels, AMutedBusSilencesThoseUnderIt)
{
    std::vector<AudioBus> buses = Tree();
    buses[0].Muted = true;
    const std::vector<BusLevel> levels = LevelsOf(buses);
    EXPECT_EQ(levels[1].Gain, 0.0f);
    EXPECT_FLOAT_EQ(levels[2].Gain, 1.0f);
}

TEST(BusLevels, ATemporaryChangeIsOverTheGamesOwnAndReachesThoseUnderIt)
{
    std::vector<AudioBus> buses = Tree();
    buses[0].ChangeGain = 0.5f;
    buses[0].ChangeLowPassHz = 800.0f;
    const std::vector<BusLevel> levels = LevelsOf(buses);
    EXPECT_FLOAT_EQ(levels[1].Gain, 0.125f);
    EXPECT_FLOAT_EQ(levels[1].LowPassHz, 800.0f);
    EXPECT_FLOAT_EQ(levels[2].Gain, 1.0f);
}

TEST(BusLevels, AWaveringBusTakesThoseUnderItAlong)
{
    std::vector<AudioBus> buses = Tree();
    buses[0].ChangePitch = 1.5f;
    buses[1].ChangePitch = 0.5f;
    const std::vector<BusLevel> levels = LevelsOf(buses);
    EXPECT_FLOAT_EQ(levels[0].Pitch, 1.5f);
    EXPECT_FLOAT_EQ(levels[1].Pitch, 0.75f);
    EXPECT_FLOAT_EQ(levels[2].Pitch, 1.0f);
}

TEST(BusLevels, TwoVolumesBelowZeroAreSilenceAndNotAGain)
{
    std::vector<AudioBus> buses = Tree();
    buses[0].Volume = -1.0f;
    buses[1].Volume = -1.0f;
    buses[2].Volume = -1.0f;
    buses[2].PlayerVolume = -1.0f;
    const std::vector<BusLevel> levels = LevelsOf(buses);
    EXPECT_EQ(levels[1].Gain, 0.0f);
    EXPECT_EQ(levels[2].Gain, 0.0f);
}

TEST(BusLevels, AVolumeThatIsNotANumberIsSilence)
{
    std::vector<AudioBus> buses = Tree();
    buses[0].Volume = std::numeric_limits<float>::quiet_NaN();
    EXPECT_EQ(LevelsOf(buses)[1].Gain, 0.0f);
    EXPECT_EQ(LevelsOf(Tree(), std::numeric_limits<float>::quiet_NaN())[2].Gain, 0.0f);
}

TEST(BusLevels, TheRoomHearsWhatIsOnTheBusThatRingsAndUnderIt)
{
    std::vector<AudioBus> buses = Tree();
    buses[0].Rings = true;
    const std::vector<BusLevel> levels = LevelsOf(buses);
    EXPECT_FLOAT_EQ(levels[0].RoomShare, 1.0f) << "its own volume is for what comes back";
    EXPECT_FLOAT_EQ(levels[1].RoomShare, 0.5f);
    EXPECT_EQ(levels[2].RoomShare, 0.0f);

    buses[1].Muted = true;
    EXPECT_EQ(LevelsOf(buses)[1].RoomShare, 0.0f);
}
