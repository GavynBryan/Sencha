// Which sounds are mixed when more are playing than can be: by priority, then loudness,
// without two near-equal sounds swapping every frame.

#include "../../engine/src/audio/VoiceScheduler.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

namespace
{
    std::vector<bool> Heard(const std::vector<VoiceBid>& bids)
    {
        std::vector<bool> heard;
        for (const VoiceBid& bid : bids)
            heard.push_back(bid.Heard);
        return heard;
    }
}

TEST(VoiceScheduler, ExactlyTheLimitAreAllHeardAndOneMoreSilencesTheQuietest)
{
    VoiceScheduler scheduler(64);
    std::vector<VoiceBid> bids;
    for (int index = 0; index < 64; ++index)
        bids.push_back({ .Loudness = 0.2f + 0.01f * static_cast<float>(index) });
    EXPECT_EQ(scheduler.Choose(bids), 0u);
    EXPECT_EQ(std::ranges::count(bids, true, &VoiceBid::Heard), 64);

    bids.push_back({ .Loudness = 0.9f });
    EXPECT_EQ(scheduler.Choose(bids), 1u);
    EXPECT_FALSE(bids.front().Heard);
    EXPECT_EQ(std::ranges::count(bids, true, &VoiceBid::Heard), 64);
}

TEST(VoiceScheduler, PriorityGoesBeforeLoudness)
{
    VoiceScheduler scheduler(1);
    std::vector<VoiceBid> bids{ { .Priority = 1, .Loudness = 1.0f }, { .Priority = 2, .Loudness = 0.1f } };
    (void)scheduler.Choose(bids);
    EXPECT_EQ(Heard(bids), (std::vector{ false, true }));
}

TEST(VoiceScheduler, AnImportantSoundTooFarToHearTakesNoPlace)
{
    VoiceScheduler scheduler(1);
    std::vector<VoiceBid> bids{ { .Priority = 9, .Loudness = 0.0f }, { .Priority = 0, .Loudness = 0.1f } };
    EXPECT_EQ(scheduler.Choose(bids), 0u);
    EXPECT_EQ(Heard(bids), (std::vector{ false, true }));
}

TEST(VoiceScheduler, ASoundBeingHeardIsNotSwappedForOneBarelyLouder)
{
    VoiceScheduler scheduler(1);
    std::vector<VoiceBid> bids{ { .Loudness = 0.50f }, { .Loudness = 0.49f } };
    (void)scheduler.Choose(bids);
    ASSERT_EQ(Heard(bids), (std::vector{ true, false }));
    bids[1].Loudness = 0.55f;
    (void)scheduler.Choose(bids);
    EXPECT_EQ(Heard(bids), (std::vector{ true, false }));
    bids[1].Loudness = 0.70f;
    (void)scheduler.Choose(bids);
    EXPECT_EQ(Heard(bids), (std::vector{ false, true }));
}

TEST(VoiceScheduler, ASilencedSoundReturnsWhenThereIsRoom)
{
    VoiceScheduler scheduler(1);
    std::vector<VoiceBid> bids{ { .Loudness = 0.9f }, { .Loudness = 0.2f } };
    (void)scheduler.Choose(bids);
    ASSERT_FALSE(bids[1].Heard);
    bids[0].Loudness = 0.0f;
    (void)scheduler.Choose(bids);
    EXPECT_EQ(Heard(bids), (std::vector{ false, true }));
}

TEST(VoiceScheduler, NothingPlayingIsNothingToDo)
{
    VoiceScheduler scheduler(4);
    EXPECT_EQ(scheduler.Choose({}), 0u);
}
