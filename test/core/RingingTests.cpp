// The ringing of a room and a single echo, checked on the samples that come out.

#include "../../engine/src/audio/mix/AudioMixer.h"
#include "../../engine/src/audio/mix/EchoTap.h"
#include "../../engine/src/audio/mix/RingingTail.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

namespace
{
    constexpr float kRate = 48000.0f;

    std::size_t FramesIn(float seconds) { return static_cast<std::size_t>(seconds * kRate); }

    double Energy(const std::vector<StereoSample>& heard, float from, float to)
    {
        double sum = 0.0;
        for (std::size_t i = FramesIn(from); i < std::min(heard.size(), FramesIn(to)); ++i)
            sum += static_cast<double>(heard[i].Left) * heard[i].Left + static_cast<double>(heard[i].Right) * heard[i].Right;
        return sum;
    }

    double DecibelsOf(double energy) { return 10.0 * std::log10(std::max(energy, 1e-30)); }

    std::vector<StereoSample> Clap(const RingingSettings& settings, float seconds)
    {
        RingingTail tail(kRate);
        tail.Set(settings, 0);
        std::vector<StereoSample> heard;
        for (std::size_t i = 0; i < FramesIn(seconds); ++i)
            heard.push_back(tail.Process(i == 0 ? 1.0f : 0.0f));
        return heard;
    }

    // How fast pitches around `hertz` die away once what made them has stopped, in decibels a second.
    // Several, because one alone beats against the few resonances next to it.
    double FallAround(const RingingSettings& settings, double hertz)
    {
        double early = 0.0, late = 0.0;
        for (int nearby = -12; nearby <= 12; ++nearby)
        {
            RingingTail tail(kRate);
            tail.Set(settings, 0);
            const double turnEach = 2.0 * std::numbers::pi * hertz * (1.0 + 0.005 * nearby) / static_cast<double>(kRate);
            std::vector<StereoSample> heard;
            for (std::size_t i = 0; i < FramesIn(1.0f); ++i)
                heard.push_back(tail.Process(
                    i < FramesIn(0.5f) ? static_cast<float>(std::sin(turnEach * static_cast<double>(i))) : 0.0f));
            early += Energy(heard, 0.6f, 0.7f);
            late += Energy(heard, 0.9f, 1.0f);
        }
        return (DecibelsOf(early) - DecibelsOf(late)) / 0.3;
    }
}

TEST(RingingTail, FallsSixtyDecibelsInTheTimeItIsGiven)
{
    for (const float seconds : { 0.4f, 1.0f, 2.5f, 6.0f })
    {
        const std::vector<StereoSample> heard = Clap({ .Seconds = seconds, .Level = 1.0f }, seconds * 0.8f);
        const double fall = DecibelsOf(Energy(heard, seconds * 0.2f, seconds * 0.4f))
                          - DecibelsOf(Energy(heard, seconds * 0.6f, seconds * 0.8f));
        EXPECT_NEAR(fall, 24.0, 2.5) << seconds;
    }
}

TEST(RingingTail, HoldsAsMuchAsItsLevelSaysHoweverLongItRings)
{
    for (const float seconds : { 0.1f, 0.5f, 2.0f, 5.0f })
        EXPECT_NEAR(DecibelsOf(Energy(Clap({ .Seconds = seconds, .Level = 0.5f }, seconds + 0.5f), 0.0f, 10.0f)), -6.0, 1.5)
            << seconds;
}

TEST(RingingTail, HighSoundsDieSoonerInADullRoom)
{
    const RingingSettings dull{ .Seconds = 2.0f, .HighShare = 0.25f, .Level = 1.0f };
    EXPECT_NEAR(FallAround(dull, 200.0), 30.0, 5.0);
    EXPECT_NEAR(FallAround(dull, 4000.0), 120.0, 15.0);
    EXPECT_NEAR(FallAround({ .Seconds = 2.0f, .Level = 1.0f }, 4000.0), 30.0, 5.0);
}

TEST(RingingTail, ReachesBothSidesAlikeButNotTheSame)
{
    const std::vector<StereoSample> heard = Clap({ .Seconds = 2.0f, .Level = 1.0f }, 2.0f);
    double left = 0.0, right = 0.0, both = 0.0;
    for (const StereoSample& sample : heard)
    {
        left += static_cast<double>(sample.Left) * sample.Left;
        right += static_cast<double>(sample.Right) * sample.Right;
        both += static_cast<double>(sample.Left) * sample.Right;
    }
    EXPECT_NEAR(DecibelsOf(left / right), 0.0, 1.0);
    EXPECT_LT(std::abs(both) / std::sqrt(left * right), 0.2);
}

TEST(RingingTail, StaysUnderControlWhileTheRoomChangesEveryFewMilliseconds)
{
    RingingTail tail(kRate);
    float loudest = 0.0f;
    for (std::size_t i = 0; i < FramesIn(20.0f); ++i)
    {
        if (i % 700 == 0)
            tail.Set({ .Seconds = i % 1400 == 0 ? 20.0f : 0.05f, .HighShare = i % 2100 == 0 ? 0.05f : 1.0f, .Level = 1.0f }, 480);
        const StereoSample heard = tail.Process(i % 97 < 48 ? 1.0f : -1.0f);
        ASSERT_TRUE(std::isfinite(heard.Left) && std::isfinite(heard.Right));
        loudest = std::max({ loudest, std::abs(heard.Left), std::abs(heard.Right) });
    }
    EXPECT_LT(loudest, 8.0f);
}

TEST(RingingTail, WalkingIntoADeadRoomEndsTheRingingOfTheLast)
{
    RingingTail tail(kRate);
    tail.Set({ .Seconds = 6.0f, .Level = 1.0f }, 0);
    std::vector<StereoSample> heard;
    for (std::size_t i = 0; i < FramesIn(1.0f); ++i)
    {
        if (i == FramesIn(0.5f))
            tail.Set({ .Seconds = 0.2f }, 480);
        heard.push_back(tail.Process(i == 0 ? 1.0f : 0.0f));
    }
    EXPECT_GT(DecibelsOf(Energy(heard, 0.4f, 0.5f)) - DecibelsOf(Energy(heard, 0.7f, 0.8f)), 50.0);
}

TEST(RingingTail, GoesQuietForGoodAndWakesAgain)
{
    RingingTail tail(kRate);
    tail.Set({ .Seconds = 0.5f, .Level = 1.0f }, 0);
    EXPECT_TRUE(tail.IsQuiet());
    (void)tail.Process(1.0f);
    EXPECT_FALSE(tail.IsQuiet());
    for (std::size_t i = 0; i < FramesIn(2.0f); ++i)
        (void)tail.Process(0.0f);
    EXPECT_TRUE(tail.IsQuiet());

    double energy = 0.0;
    for (std::size_t i = 0; i < FramesIn(1.0f); ++i)
    {
        const StereoSample heard = tail.Process(i == 0 ? 1.0f : 0.0f);
        energy += static_cast<double>(heard.Left) * heard.Left + static_cast<double>(heard.Right) * heard.Right;
    }
    EXPECT_NEAR(DecibelsOf(energy), 0.0, 1.5);
}

TEST(RingingTail, WhatRangInAHallGoesQuietInTheTiniestSpace)
{
    RingingTail tail(kRate);
    tail.Set({ .Seconds = 3.0f, .HighShare = 0.5f, .Level = 1.0f }, 0);
    for (std::size_t i = 0; i < FramesIn(1.0f); ++i)
        (void)tail.Process(std::sin(static_cast<float>(i) * 0.01f));
    tail.Set({ .Seconds = 0.02f, .HighShare = 0.47f, .Level = 1.0f }, 4800);
    for (std::size_t i = 0; i < FramesIn(2.0f); ++i)
        (void)tail.Process(0.0f);
    EXPECT_TRUE(tail.IsQuiet());
}

TEST(RingingTail, SettingsThatAreNoNumbersAreHarmless)
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (const StereoSample& sample : Clap({ .Seconds = nan, .HighShare = nan, .Level = nan }, 0.2f))
        ASSERT_EQ(sample.Left, 0.0f);
}

TEST(EchoTap, ComesBackOnceAfterItsDelay)
{
    EchoTap echo(kRate, 1.0f);
    echo.Set(0.175f, 0.5f, 0);
    for (std::size_t i = 0; i < FramesIn(0.5f); ++i)
        ASSERT_FLOAT_EQ(echo.Process(i == 0 ? 1.0f : 0.0f), i == 8400 ? 0.5f : 0.0f) << i;
}

TEST(EchoTap, HoldsADelayThatIsTooLongToItsLongest)
{
    EchoTap echo(kRate, 0.1f);
    echo.Set(3.0f, 1.0f, 0);
    for (std::size_t i = 0; i < FramesIn(0.2f); ++i)
        ASSERT_FLOAT_EQ(echo.Process(i == 0 ? 1.0f : 0.0f), i == 4800 ? 1.0f : 0.0f) << i;
}

TEST(EchoTap, ChangingTheDelayBendsNoPitchAndNeverClicks)
{
    EchoTap echo(kRate, 1.0f);
    echo.Set(0.1f, 1.0f, 0);
    constexpr double kTurnEach = 2.0 * std::numbers::pi * 200.0 / 48000.0;
    float before = 0.0f;
    for (std::size_t i = 0; i < FramesIn(2.0f); ++i)
    {
        if (i > FramesIn(0.5f) && i % 500 == 0)
            echo.Set(0.1f + static_cast<float>(i % 7) * 0.05f, 1.0f, 480);
        const float heard = echo.Process(static_cast<float>(std::sin(kTurnEach * static_cast<double>(i))));
        // The tone's own steepest step, and a little for one place fading into the other.
        ASSERT_LT(std::abs(heard - before), kTurnEach + 0.002) << i;
        before = heard;
    }
}

TEST(EchoTap, TakingItAwayPlaysNothingEarly)
{
    EchoTap echo(kRate, 1.0f);
    echo.Set(0.2f, 0.3f, 0);
    for (std::size_t i = 0; i < FramesIn(0.1f); ++i)
        ASSERT_EQ(echo.Process(0.5f), 0.0f);
    echo.Set(0.0f, 0.3f, 4800); // the device can come between the two being told
    echo.Set(0.0f, 0.0f, 4800);
    for (std::size_t i = 0; i < FramesIn(0.3f); ++i)
        ASSERT_EQ(echo.Process(0.5f), 0.0f) << "it was gone before the first of it was due, " << i;
}

namespace
{
    constexpr RoomSound kHall{ .RingSeconds = 3.0f, .RingHighShare = 0.5f, .RingLevel = 0.5f, .EchoSeconds = 0.2f,
                               .EchoLevel = 0.3f };

    // A tenth of a second of noise, the same every time.
    AudioClip Burst()
    {
        AudioClip clip{ .Samples = {}, .SampleRate = AudioMixer::kSampleRate, .ChannelCount = 1 };
        std::uint32_t state = 1;
        for (std::size_t i = 0; i < FramesIn(0.1f); ++i)
        {
            state = state * 1664525u + 1013904223u;
            clip.Samples.push_back(static_cast<std::int16_t>(static_cast<std::int32_t>(state) >> 18));
        }
        return clip;
    }

    double LoudnessOfNext(AudioMixer& mixer, float seconds)
    {
        std::vector<float> stereo(FramesIn(seconds) * 2);
        mixer.Render(stereo);
        double sum = 0.0;
        for (const float sample : stereo)
            sum += static_cast<double>(sample) * sample;
        return sum;
    }
}

TEST(MixerRoom, RingsOnAfterTheSoundHasStopped)
{
    const AudioClip clip = Burst();
    AudioMixer mixer(1);
    mixer.SetRoom(kHall);
    ASSERT_TRUE(mixer.Start(0, { .Body = &clip }, { .RoomShare = 1.0f }));
    (void)LoudnessOfNext(mixer, 0.15f);
    mixer.Stop(0);
    EXPECT_FALSE(mixer.IsSounding(0));
    EXPECT_GT(LoudnessOfNext(mixer, 0.5f), 0.1);
}

TEST(MixerRoom, HearsASoundTooFarOffToBeHeardItself)
{
    const AudioClip clip = Burst();
    AudioMixer mixer(1);
    mixer.SetRoom(kHall);
    ASSERT_TRUE(mixer.Start(0, { .Body = &clip }, { .Gain = 0.0f, .RoomShare = 1.0f }));
    EXPECT_GT(LoudnessOfNext(mixer, 0.5f), 0.1);
}

TEST(MixerRoom, AddsNothingToASoundWithNoShare)
{
    const AudioClip clip = Burst();
    AudioMixer roomless(1), inHall(1);
    inHall.SetRoom(kHall);
    ASSERT_TRUE(roomless.Start(0, { .Body = &clip }, {}));
    ASSERT_TRUE(inHall.Start(0, { .Body = &clip }, {}));
    std::vector<float> without(FramesIn(0.5f) * 2), with(FramesIn(0.5f) * 2);
    roomless.Render(without);
    inHall.Render(with);
    EXPECT_EQ(without, with);
}

TEST(MixerRoom, TakingItsLevelAwaySilencesWhatIsAlreadyRinging)
{
    const AudioClip clip = Burst();
    AudioMixer mixer(1);
    mixer.SetRoom(kHall);
    ASSERT_TRUE(mixer.Start(0, { .Body = &clip }, { .RoomShare = 1.0f }));
    (void)LoudnessOfNext(mixer, 0.3f);
    mixer.SetRoomLevel(0.0f, kUnfilteredHz);
    (void)LoudnessOfNext(mixer, 0.02f);
    EXPECT_EQ(LoudnessOfNext(mixer, 0.5f), 0.0);
}

TEST(MixerRoom, LeavesNoNumbersTooSmallToBeQuickOnceItHasDiedAway)
{
    const AudioClip clip = Burst();
    AudioMixer mixer(1);
    mixer.SetRoom({ .RingSeconds = 0.3f, .RingHighShare = 0.5f, .RingLevel = 0.5f });
    mixer.SetRoomLevel(1.0f, 800.0f);
    ASSERT_TRUE(mixer.Start(0, { .Body = &clip }, { .RoomShare = 1.0f }));
    (void)LoudnessOfNext(mixer, 4.0f);
    std::vector<float> stereo(1024);
    mixer.Render(stereo);
    EXPECT_TRUE(std::ranges::all_of(stereo, [](float sample) { return sample == 0.0f; }));
}

TEST(MixerRoom, SoundsTheSameHoweverTheStreamIsCut)
{
    const AudioClip clip = Burst();
    std::vector<std::vector<float>> heard;
    for (const std::size_t frames : { 24000u, 512u, 37u })
    {
        AudioMixer mixer(1);
        mixer.SetRoom(kHall);
        ASSERT_TRUE(mixer.Start(0, { .Body = &clip }, { .RoomShare = 1.0f }));
        std::vector<float> stereo(24000 * 2);
        for (std::size_t at = 0; at < stereo.size(); at += frames * 2)
            mixer.Render(std::span(stereo).subspan(at, std::min(frames * 2, stereo.size() - at)));
        heard.push_back(std::move(stereo));
    }
    EXPECT_EQ(heard[0], heard[1]);
    EXPECT_EQ(heard[0], heard[2]);
}
