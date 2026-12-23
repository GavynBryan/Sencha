// The owner and the device's thread share a mixer: what is asked for is played, what is
// given back is reusable, and a clip lives until the last sample of it has been read.

#include "../../engine/src/audio/mix/ThreadedMixer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace
{
    std::shared_ptr<const AudioClip> Steady(std::size_t frames)
    {
        return std::make_shared<const AudioClip>(AudioClip{
            .Samples = std::vector<std::int16_t>(frames, 8000), .SampleRate = AudioMixer::kSampleRate, .ChannelCount = 1 });
    }

    std::optional<std::uint32_t> StartOn(ThreadedMixer& mixer, VoiceRange among, std::shared_ptr<const AudioClip> clip,
                                         bool looping)
    {
        const std::optional<std::uint32_t> voice = mixer.FindFreeVoice(among);
        if (voice)
            mixer.Start(*voice, { .Body = std::move(clip), .Looping = looping }, {});
        return voice;
    }

    float Render(ThreadedMixer& mixer, std::size_t frames)
    {
        std::vector<float> stereo(frames * 2);
        mixer.Render(stereo);
        return std::abs(*std::ranges::max_element(stereo, {}, [](float sample) { return std::abs(sample); }));
    }
}

TEST(ThreadedMixer, AStartedClipPlaysAndEnds)
{
    ThreadedMixer mixer(2);
    const auto voice = StartOn(mixer, { 0, 2 }, Steady(1000), false);
    ASSERT_TRUE(voice.has_value());
    EXPECT_FALSE(mixer.HasEnded(*voice)) << "it has not been heard yet";
    EXPECT_GT(Render(mixer, 500), 0.1f);
    EXPECT_FALSE(mixer.HasEnded(*voice));
    (void)Render(mixer, 1000);
    EXPECT_TRUE(mixer.HasEnded(*voice));
}

TEST(ThreadedMixer, AClipIsKeptUntilItsFadeIsOver)
{
    ThreadedMixer mixer(1);
    std::shared_ptr<const AudioClip> clip = Steady(48000);
    const std::weak_ptr<const AudioClip> watched = clip;
    const auto voice = StartOn(mixer, { 0, 1 }, std::move(clip), true);
    ASSERT_TRUE(voice.has_value());
    (void)Render(mixer, 480);

    mixer.Stop(*voice);
    (void)Render(mixer, 48);
    mixer.ReleaseFinished();
    EXPECT_FALSE(watched.expired()) << "one millisecond into the fade it is still being read";
    (void)Render(mixer, 480);
    mixer.ReleaseFinished();
    EXPECT_TRUE(watched.expired());
}

TEST(ThreadedMixer, AVoiceIsReusedOnlyOnceEndedAndGivenBack)
{
    ThreadedMixer mixer(1);
    const auto voice = StartOn(mixer, { 0, 1 }, Steady(100), false);
    ASSERT_TRUE(voice.has_value());
    (void)Render(mixer, 480);
    ASSERT_TRUE(mixer.HasEnded(*voice));
    EXPECT_FALSE(StartOn(mixer, { 0, 1 }, Steady(100), false).has_value()) << "its owner has not given it back";
    mixer.Stop(*voice);
    EXPECT_TRUE(StartOn(mixer, { 0, 1 }, Steady(100), false).has_value());
}

TEST(ThreadedMixer, AVoiceStoppedBeforeTheDeviceSawItIsNeverHeard)
{
    ThreadedMixer mixer(1);
    const auto voice = StartOn(mixer, { 0, 1 }, Steady(1000), false);
    ASSERT_TRUE(voice.has_value());
    mixer.Stop(*voice);
    EXPECT_EQ(Render(mixer, 480), 0.0f);
    EXPECT_TRUE(mixer.HasEnded(*voice));
}

TEST(ThreadedMixer, ASoundPausedBeforeTheDeviceSawItWaitsAtItsStart)
{
    ThreadedMixer mixer(1);
    const auto voice = StartOn(mixer, { 0, 1 }, Steady(480), false);
    ASSERT_TRUE(voice.has_value());
    mixer.SetPaused(*voice, true);
    EXPECT_EQ(Render(mixer, 4800), 0.0f);
    EXPECT_FALSE(mixer.HasEnded(*voice));
    mixer.SetPaused(*voice, false);
    EXPECT_GT(Render(mixer, 480), 0.1f);
}

TEST(ThreadedMixer, ASoundTakesNoVoiceOutsideItsRange)
{
    ThreadedMixer mixer(3);
    EXPECT_EQ(StartOn(mixer, { 1, 2 }, Steady(100), false), 1u);
    EXPECT_EQ(StartOn(mixer, { 1, 2 }, Steady(100), false), 2u);
    EXPECT_FALSE(StartOn(mixer, { 1, 2 }, Steady(100), false).has_value());
    EXPECT_EQ(StartOn(mixer, { 0, 1 }, Steady(100), false), 0u);
}

TEST(ThreadedMixer, SettingsAndPauseReachASoundAlreadyPlaying)
{
    ThreadedMixer mixer(1);
    const auto voice = StartOn(mixer, { 0, 1 }, Steady(48000), true);
    ASSERT_TRUE(voice.has_value());
    const float full = Render(mixer, 1000);
    mixer.Set(*voice, { .Gain = 0.5f });
    (void)Render(mixer, 1000);
    EXPECT_NEAR(Render(mixer, 1000), full * 0.5f, 1e-3f);
    mixer.SetPaused(*voice, true);
    (void)Render(mixer, 1000);
    EXPECT_EQ(Render(mixer, 1000), 0.0f);
    EXPECT_FALSE(mixer.HasEnded(*voice));
    mixer.SetPaused(*voice, false);
    EXPECT_GT(Render(mixer, 1000), 0.05f);
}

TEST(ThreadedMixer, ALoopLetGoPlaysItsEndAndTheNextSoundOnThatVoiceDoesNot)
{
    ThreadedMixer mixer(1);
    const std::shared_ptr<const AudioClip> end = Steady(1000);
    mixer.Start(0, { .Body = Steady(100), .End = end, .Looping = true }, {});
    (void)Render(mixer, 480);
    mixer.LetGo(0);
    (void)Render(mixer, 480);
    mixer.ReleaseFinished();
    EXPECT_FALSE(mixer.HasEnded(0));
    EXPECT_GT(end.use_count(), 1) << "it is still being read";
    (void)Render(mixer, 480);
    EXPECT_FALSE(mixer.HasEnded(0)) << "asked for in every block, it still began once";
    (void)Render(mixer, 480);
    EXPECT_TRUE(mixer.HasEnded(0));
    mixer.Stop(0);
    mixer.ReleaseFinished();
    EXPECT_EQ(end.use_count(), 1);

    mixer.Start(0, { .Body = Steady(100), .Looping = true }, {});
    (void)Render(mixer, 4800);
    EXPECT_FALSE(mixer.HasEnded(0)) << "it was not let go";
}

TEST(ThreadedMixer, ALoopLetGoBeforeTheDeviceSawItPlaysItsEnd)
{
    ThreadedMixer mixer(1);
    mixer.Start(0, { .Body = Steady(100), .End = Steady(1000), .Looping = true }, {});
    mixer.LetGo(0);
    EXPECT_GT(Render(mixer, 960), 0.1f);
    (void)Render(mixer, 41);
    EXPECT_TRUE(mixer.HasEnded(0));
}

TEST(ThreadedMixer, TwoThreadsSharingItLeaveNoVoiceBehind)
{
    constexpr std::uint32_t kVoices = 8;
    ThreadedMixer mixer(kVoices);
    std::atomic<bool> finished = false;
    std::thread device([&] {
        while (!finished.load())
            (void)Render(mixer, 64);
    });

    std::vector<std::uint32_t> held;
    std::uint32_t started = 0;
    while (started < 2000)
    {
        if (const auto voice = mixer.FindFreeVoice({ 0, kVoices }))
        {
            mixer.Start(*voice, { .Body = Steady(100 + started % 400), .End = Steady(50), .Looping = started % 3 == 0 }, {});
            if (started % 5 == 0)
                mixer.LetGo(*voice);
            held.push_back(*voice);
            ++started;
        }
        if (!held.empty() && (started % 2 == 0 || held.size() == kVoices))
        {
            mixer.Set(held.front(), { .Gain = 0.3f, .Pan = 0.5f });
            mixer.Stop(held.front());
            held.erase(held.begin());
        }
        mixer.ReleaseFinished();
    }
    for (const std::uint32_t voice : held)
        mixer.Stop(voice);
    finished = true;
    device.join();

    (void)Render(mixer, 480);
    for (std::uint32_t voice = 0; voice < kVoices; ++voice)
        EXPECT_TRUE(StartOn(mixer, { 0, kVoices }, Steady(100), false).has_value()) << voice;
}

TEST(ThreadedMixer, EveryPartOfTheRoomReachesTheDevice)
{
    constexpr RoomSound kRinging{ .RingSeconds = 2.0f, .RingHighShare = 1.0f, .RingLevel = 0.5f };
    const auto heardIn = [](const RoomSound& room, float level, float lowPassHz) {
        ThreadedMixer mixer(1);
        mixer.SetRoom(room);
        mixer.SetRoomLevel(level, lowPassHz);
        mixer.Start(0, { .Body = Steady(4800), .Looping = false }, { .Gain = 0.0f, .RoomShare = 1.0f });
        (void)Render(mixer, 9600);
        return Render(mixer, 48000);
    };
    const float ringing = heardIn(kRinging, 1.0f, kUnfilteredHz);
    EXPECT_GT(ringing, 0.001f);
    EXPECT_EQ(heardIn({}, 1.0f, kUnfilteredHz), 0.0f);
    EXPECT_EQ(heardIn(kRinging, 0.0f, kUnfilteredHz), 0.0f);
    EXPECT_NEAR(heardIn(kRinging, 0.5f, kUnfilteredHz), ringing * 0.5f, ringing * 0.01f);
    EXPECT_LT(heardIn(kRinging, 1.0f, 20.0f), ringing * 0.9f);
    EXPECT_NE(heardIn({ .RingSeconds = 0.2f, .RingHighShare = 1.0f, .RingLevel = 0.5f }, 1.0f, kUnfilteredHz), ringing);
    EXPECT_NE(heardIn({ .RingSeconds = 2.0f, .RingHighShare = 0.2f, .RingLevel = 0.5f }, 1.0f, kUnfilteredHz), ringing);
    EXPECT_GT(heardIn({ .EchoSeconds = 0.5f, .EchoLevel = 0.5f }, 1.0f, kUnfilteredHz), 0.01f);
}
